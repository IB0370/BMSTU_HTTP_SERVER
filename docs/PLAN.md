# План работ BMSTU_HTTP_SERVER

Вариант 4 — work-stealing пул. Срок — 6 недель, контрольные точки: v0.1, v0.2, v0.3, v1.0.

## Где мы сейчас

- `main` (`bef3aa3`): v0.1–v0.2 — однопоточный сервер: приём соединения, HTTP-парсер,
  роутер, все 8 ручек, 20 тестов (config, storage, smoke), Dockerfile.
- ветка `feat/v0.3-pool-storage` (PR #14), часть A:
  - `src/pool/thread_pool.h` — work-stealing пул;
  - `src/storage/sharded_storage.*` — 16 шардов; флаг `--storage global|sharded`;
  - `main.cpp` — выбор хранилища и пула; ждёт `HttpServer(port, storage, pool)`;
  - тесты: +4 пула, +3 config, storage_test на обеих реализациях (всего 37);
  - `tools/race_test.cpp` — тест на гонку (1000×100);
  - `scripts/seed.sh`, `scripts/lua/*.lua`;
  - README (разделы Ивана), этот план, CI.

## Осталось до v0.3

| # | Задача | Кто | Файлы |
|---|---|---|---|
| 1 | epoll-реактор: принимать соединения, читать/писать, отдавать обработку в пул; `HttpServer(port, storage, pool)`; graceful shutdown | Валерия | `src/net/server.h/.cpp`, `src/net/tcp_listener.*` |
| 2 | unit-тесты парсера | Валерия | `tests/test_parser.cpp` (+ строка в `tests/CMakeLists.txt`) |
| 3 | ревью PR #14 | Валерия | GitHub |
| 4 | прогнать TSan/ASan на целом сервере + `race_test` | Иван | |
| 5 | после мержа PR #14 — тег `v0.3` | Иван | git |

После пунктов 1–2 сборка идёт штатной командой `cmake --build build -j`, работают все тесты и
`race_test`.

## Неделя 5 — замеры

- `wrk -t4 -c... -d60s --latency -s scripts/lua/<сценарий>.lua http://127.0.0.1:8080`
- сценарии: A health, B read-heavy, C write-heavy, D hot-key, E mixed; 100 / 1000 / 10000 соединений.
- метрики: RPS, p50 / p99 / p99.9, ошибки, память.
- `PERF.md`: таблицы и график, сравнение `--storage global` и `--storage sharded`, узкое место.
- сценарии: Иван — C, D; Валерия — A, B, E.

## Неделя 6 — v1.0

- README: архитектура, синхронизация, вклад участников.
- PERF.md, тег v1.0, защита.

## Владельцы файлов

| Файл / тема | Владелец |
|---|---|
| `CMakeLists.txt`, `tests/CMakeLists.txt` | Иван |
| `docs/PLAN.md`, CI, теги | Иван |
| README: сборка, пул, хранилище, синхронизация | Иван |
| README: сеть, HTTP, epoll, схема потоков | Валерия |
| PERF.md: пул / хранилище | Иван |
| PERF.md: сеть, сценарии | Валерия |
| `tests/test_parser.cpp` | Валерия |

Бонусы: CI с TSan — Иван; сравнение стратегий блокировки — Иван; graceful shutdown под
нагрузкой — Валерия; HTTP pipelining — Валерия.

## Правила

- `main` защищён: изменения только через PR с ревью второго участника.
- Сообщения коммитов — Conventional Commits: `feat:`, `fix:`, `docs:`, `test:`, `perf:`, `ci:`.
- Теги на контрольных точках: v0.1, v0.2, v0.3, v1.0 — ставит Иван после мержа.
