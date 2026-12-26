# План работ BMSTU_HTTP_SERVER

Вариант 4 — work-stealing пул. Контрольные точки: v0.1, v0.2, v0.3, v1.0.

## Сделано

- **v0.1–v0.2** — однопоточный сервер: сокеты, HTTP-парсер, роутер, 8 ручек, 20 тестов,
  Dockerfile.
- **v0.3** — модель конкурентности варианта 4:
  - `src/pool/thread_pool.h` — work-stealing пул (у каждого воркера своя `deque` и
    свой мьютекс, кража через `try_to_lock`, сон на `condition_variable`, `shutdown` с `join`);
  - `src/storage/sharded_storage.*` — 16 шардов, у каждого свой мьютекс и `map`;
  - `--storage global|sharded`, `ShardedStorage` и `GlobalMutexStorage` за одним `IStorage`;
  - `src/net/server.*` — epoll-реактор + `ThreadPool`: `EPOLLONESHOT`, неблокирующий
    `accept4`, частичные записи (`EPOLLOUT`), keep-alive, pipelining, graceful shutdown;
  - `tests/test_parser.cpp` — 10 тестов парсера; `tests/test_pool.cpp` — 4 теста пула;
    storage_test — `TYPED_TEST` на обе реализации;
  - всего 47 тестов; Release, TSan, ASan+UBSan — зелёные; `race_test 1000×100` → value=100000;
  - `tools/race_test.cpp`, `scripts/seed.sh`, `scripts/bench.sh`, `scripts/lua/*.lua`;
  - README, этот план, CI (`.github/workflows/ci.yml`).
- **v1.0** — нагрузочные замеры `wrk` (сценарии A–E × 100/1000/10000 соединений × 60 с),
  `PERF.md` с таблицами и графиком, финальный README и теги.

## Владельцы файлов

| Файл / тема | Владелец |
|---|---|
| `CMakeLists.txt`, `tests/CMakeLists.txt` | Иван |
| `docs/PLAN.md`, CI, теги | Иван |
| README: сборка, пул, хранилище, синхронизация | Иван |
| README: сеть, HTTP, epoll, схема потоков | Валерия |
| PERF.md: пул / хранилище | Иван |
| PERF.md: сеть, сценарии | Валерия |
| `tests/test_parser.cpp`, `scripts/lua/read_heavy.lua` | Валерия |

Бонусы: CI с TSan — Иван; сравнение стратегий блокировки — Иван; graceful shutdown под
нагрузкой — Валерия; HTTP pipelining — Валерия.

## Правила

- `main` защищён: изменения только через PR с ревью второго участника.
- Сообщения коммитов — Conventional Commits: `feat:`, `fix:`, `docs:`, `test:`, `perf:`, `ci:`.
- Теги на контрольных точках: v0.1, v0.2, v0.3, v1.0 — ставит Иван после мержа.
