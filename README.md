# BMSTU HTTP server (C++20)

Учебный многопоточный HTTP/1.1-сервер: in-memory коллекция объектов `item`, 8 ручек, JSON.
**Вариант 4 — work-stealing пул потоков.**

## Команда

| Участник | Зона ответственности |
|---|---|
| Божемской Иван | work-stealing пул, хранилище, конфиг, `main.cpp`, тест на гонку, сборка и CI |
| Гребенюк Валерия | сеть (epoll-реактор), HTTP-парсер, роутер, тесты парсера |

## Сборка

Требования: Linux x86_64, GCC ≥ 12 или Clang ≥ 15, CMake ≥ 3.16, `nlohmann/json`, GoogleTest
(если системного GTest нет, CMake сам скачает его).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
```

## Запуск

```bash
./build/server --port 8080 --threads 8
```

| Флаг | По умолчанию | Смысл |
|---|---|---|
| `--port` | `8080` | порт прослушивания (1..65535) |
| `--threads` | `4` | число воркеров пула (1..1024) |
| `--storage` | `global` | реализация хранилища: `global` или `sharded` |
| `--help`, `-h` | | справка |

Сервер корректно завершается по SIGINT/SIGTERM: перестаёт принимать новые соединения,
дожидается текущих задач пула и останавливает потоки (`join`, без `detach`).

## API

| # | Метод и путь | Что делает | Ответ |
|---|---|---|---|
| 1 | `GET /health` | проверка живости | `200 {"status":"ok"}` |
| 2 | `GET /items?offset=0&limit=100` | список с пагинацией | `200 [...]` |
| 3 | `GET /items/{id}` | получить объект | `200` / `404` |
| 4 | `POST /items` | создать (`name`, `value`) | `201` + объект |
| 5 | `PUT /items/{id}` | полная замена | `200` / `404` / `409` |
| 6 | `PATCH /items/{id}` | частичное обновление | `200` / `404` / `409` |
| 7 | `DELETE /items/{id}` | удалить | `204` / `404` |
| 8 | `POST /items/{id}/increment` | атомарно `value += delta` | `200` + объект / `404` |

Тела запросов и ответов — JSON (`Content-Type: application/json`). `version` растёт при каждом
изменении. В `PUT`/`PATCH` можно передать `version` — при несовпадении вернётся `409 Conflict`.
Поддерживается HTTP/1.1 keep-alive; некорректный запрос даёт `400` и не роняет сервер.

## Архитектура

```
клиенты ──TCP──▶ epoll-реактор (один поток)
                      │  события готовности сокетов
                      ▼
                pool.submit(задача)
                      │
        ┌─────────────┴──────────────┐
        ▼                            ▼
   воркер 0 … воркер N-1   (у каждого своя очередь задач и свой мьютекс)
        │
        ▼
   http::handle_request(req, storage) ──▶ IStorage
        │                                   ├─ GlobalMutexStorage
        ▼                                   └─ ShardedStorage (16 шардов)
   ответ клиенту
```

- **Реактор** (Валерия) — один поток с `epoll`: слушает неблокирующий сокет, принимает
  соединения, читает и пишет данные, а обработку отдаёт в пул через `pool.submit(...)`.
  Благодаря `EPOLLONESHOT` одно соединение в каждый момент обрабатывает только один воркер.
- **Пул** (Иван) — N потоков-воркеров (`--threads`), work-stealing: у каждого своя `std::deque`.
- **Хранилище** (Иван) — интерфейс `IStorage` и две реализации: глобальный мьютекс или
  16 шардов (`--storage`).

### Пул потоков (work-stealing)

У каждого воркера своя очередь `std::deque<Task>` и свой `std::mutex`.

- `submit(task)`: выбирает воркера по кругу (`next_.fetch_add(1) % N`) и кладёт задачу в конец
  его очереди (`push_back`); `pending_.fetch_add(1)`; `notify_one()`.
- Воркер сначала берёт свою задачу с конца (`back`), затем пытается «украсть» чужую с начала
  (`front`) через `try_to_lock` (не ждёт, если сосед занят). Если задач нет — засыпает на
  `std::condition_variable` с предикатом `stop_ || pending_ > 0`.
- `shutdown()`: `stop_.exchange(true)`, `notify_all()`, `join()` всех потоков. Воркер выходит,
  только когда `stop_ == true` и `pending_ == 0`, т.е. все задачи доделаны.
- `pending_` и `stop_` — `std::atomic`; `alignas(64)` у `Worker` — чтобы не было false sharing.
- `task()` вызывается в `try/catch (...)`: задача не должна ронять поток.

### Синхронизация хранилища

Две реализации за одним интерфейсом `IStorage`, переключаются `--storage`:

- **`GlobalMutexStorage`** (по умолчанию) — один `std::mutex` на весь `std::map`. Просто, но все
  запросы к хранилищу сериализуются.
- **`ShardedStorage`** — 16 шардов; у каждого свой `std::mutex` и свой `std::map`. Шард
  выбирается как `id % 16`. `create` получает id через атомарный `next_id_.fetch_add(1)` — без
  общего замка. `get`/`replace`/`patch`/`remove`/`increment` блокируют только свой шард.
- `list` обходит шарды по очереди: одновременно держится максимум один замок (deadlock
  невозможен), копии сортируются по `id`, потом применяются `offset`/`limit`.
- Наружу отдаются копии `Item`, а не ссылки — после снятия замка объект может быть удалён
  другим потоком.
- `PUT`/`PATCH` с `version` — оптимистичная блокировка: проверка версии и изменение делаются под
  одним замком; при несовпадении — `VersionConflict` (409).
- `increment` — «прочитать–прибавить–записать» под замком шарда, поэтому параллельные
  инкременты не теряются.

## Тесты

```bash
cmake --build build -j
cd build && ctest --output-on-failure      # 47 тестов
```

- `tests/storage_test.cpp` — 9 тестов хранилища (create, get, replace, patch, list, remove,
  increment, конкурентный increment) через `TYPED_TEST` на обоих хранилищах + тест на 0 шардов;
- `tests/test_pool.cpp` — 4 теста пула (100000 задач, submit после shutdown, 0 потоков,
  деструктор ждёт задачи);
- `tests/config_test.cpp` — 12 тестов разбора аргументов (`--port`, `--threads`, `--storage`, `--help`);
- `tests/test_parser.cpp` — 10 тестов HTTP-парсера;
- `tests/smoke_test.cpp` — 2 инфраструктурных теста.

Санитайзеры:

```bash
cmake -B build-tsan -DCMAKE_CXX_FLAGS="-fsanitize=thread -g" && cmake --build build-tsan -j
(cd build-tsan && ctest --output-on-failure)

cmake -B build-asan -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -g" && cmake --build build-asan -j
(cd build-asan && ctest --output-on-failure)
```

CI (`.github/workflows/ci.yml`) прогоняет эти же 47 тестов в Release, TSan и ASan + UBSan на каждый PR.

Тест на гонку — отдельный клиент на C++:

```bash
./build/race_test 8080 1000 100
```

создаёт объект, 1000 потоков делают по 100 инкрементов, потом проверяет, что `value == 100000`.

Нагрузочные тесты — `wrk` со скриптами `scripts/lua/*.lua`: `scripts/bench.sh` гоняет
сценарии A–E при 100 / 1000 / 10000 соединениях; результаты и выводы — в [PERF.md](PERF.md).

## Структура

```
src/config/    разбор аргументов
src/http/      парсер HTTP и роутер (8 ручек)
src/net/       сокеты, epoll-сервер
src/pool/      ThreadPool (work-stealing)
src/storage/   IStorage, GlobalMutexStorage, ShardedStorage
tests/         GoogleTest
tools/         race_test.cpp — тест на гонку
scripts/       seed.sh, bench.sh и lua-сценарии для wrk
docs/          PLAN.md, графики
perf/raw/      сырые результаты wrk
```

Документы: [docs/PLAN.md](docs/PLAN.md) — план и распределение задач, `PERF.md` — замеры.
