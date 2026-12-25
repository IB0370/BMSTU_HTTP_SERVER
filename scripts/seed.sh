#!/usr/bin/env bash
# Наполняет хранилище объектами для нагрузочных тестов.
# Использование: scripts/seed.sh [count] [port]
set -euo pipefail

COUNT="${1:-1000}"
PORT="${2:-8080}"
BASE="http://127.0.0.1:${PORT}"

for i in $(seq 1 "$COUNT"); do
    curl -s -o /dev/null -X POST "$BASE/items" \
        -H 'Content-Type: application/json' \
        -d "{\"name\":\"seed-$i\",\"value\":$i}"
done

echo "seeded $COUNT items on port $PORT"
