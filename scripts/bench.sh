#!/usr/bin/env bash
# Нагрузочный прогон: 5 сценариев × 3 уровня соединений × 60 секунд.
# Нужны: собранный ./build/server, wrk, curl, скрипты scripts/lua/*.lua.
# Результаты: perf/raw/<сценарий>_<соединения>.txt
# Запуск из любой папки: scripts/bench.sh
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || exit 1

# 10000 соединений на оба конца — нужно больше 10240 fd
ulimit -n 200000 || true

OUT=perf/raw
mkdir -p "$OUT"
PORT=18080
THREADS=6      # = числу ядер (nproc)
DUR=60s
WT=4           # потоки самого wrk
SPID=""

start_server() {
    local storage="${1:-global}"
    nohup ./build/server --port "$PORT" --threads "$THREADS" --storage "$storage" > /tmp/bench_srv.log 2>&1 &
    SPID=$!
    for _ in $(seq 1 60); do
        if curl -s -o /dev/null --max-time 1 "http://127.0.0.1:$PORT/health"; then
            return 0
        fi
        sleep 0.1
    done
    echo "server start failed"
    return 1
}

stop_server() {
    if [ -n "$SPID" ] && kill -0 "$SPID" 2>/dev/null; then
        kill -TERM "$SPID"
        wait "$SPID" 2>/dev/null
    fi
    SPID=""
}

seed1000() {
    bash scripts/seed.sh 1000 "$PORT" > /tmp/bench_seed.log 2>&1
    echo "seed done: $(tail -1 /tmp/bench_seed.log)"
}

run_case() {
    local scen=$1 conn=$2 script=$3
    local out="$OUT/${scen}_${conn}.txt"
    local rss
    rss=$(awk '/VmRSS/{print $2}' "/proc/$SPID/status")
    {
        echo "scenario=$scen connections=$conn threads=$THREADS duration=$DUR"
        echo "rss_before_kb=$rss"
    } > "$out"

    if [ -n "$script" ]; then
        wrk -t"$WT" -c"$conn" -d"$DUR" --latency -s "$script" "http://127.0.0.1:$PORT" >> "$out" 2>&1
    else
        wrk -t"$WT" -c"$conn" -d"$DUR" --latency "http://127.0.0.1:$PORT/health" >> "$out" 2>&1
    fi
    echo "wrk_exit=$?" >> "$out"
    {
        echo "rss_after_kb=$(awk '/VmRSS/{print $2}' "/proc/$SPID/status")"
        echo "hwm_kb=$(awk '/VmHWM/{print $2}' "/proc/$SPID/status")"
    } >> "$out"
    echo "done $scen $conn: $(grep 'Requests/sec' "$out" | tail -1)"
}

echo "start $(date -u +%H:%M:%S)"

# A. Health: 100% GET /health
echo "=== A ==="
start_server global || exit 1
for c in 100 1000 10000; do run_case A "$c" ""; done
stop_server

# B. Read-heavy: 90% GET /items/{id}, 10% PATCH
echo "=== B ==="
start_server global || exit 1
seed1000
for c in 100 1000 10000; do run_case B "$c" "scripts/lua/read_heavy.lua"; done
stop_server

# C. Write-heavy: 50% POST, 30% PUT/PATCH, 20% DELETE
echo "=== C ==="
start_server global || exit 1
seed1000
for c in 100 1000 10000; do run_case C "$c" "scripts/lua/write_heavy.lua"; done
stop_server

# D. Hot key: 100% POST /items/1/increment
echo "=== D ==="
start_server global || exit 1
curl -s -o /dev/null -X POST "http://127.0.0.1:$PORT/items" \
    -H 'Content-Type: application/json' -d '{"name":"hot","value":0}'
for c in 100 1000 10000; do run_case D "$c" "scripts/lua/increment.lua"; done
stop_server

# E. Mixed: все 8 ручек поровну
echo "=== E ==="
start_server global || exit 1
seed1000
for c in 100 1000 10000; do run_case E "$c" "scripts/lua/mixed.lua"; done
stop_server

echo "ALL_DONE $(date -u +%H:%M:%S)"
