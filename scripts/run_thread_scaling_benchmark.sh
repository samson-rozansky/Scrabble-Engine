#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
  cat <<'USAGE'
Run thread-scaling benchmarks for greedy best-move search and generate one graph.

Environment variables:
  GAMES        Number of deterministic games per thread count. Default: 50
  BASE_SEED    Seed for game 0. Game N uses BASE_SEED + N. Default: 1
  MAX_TURNS    Safety cap per game. Default: 500
  LEXICON      Newline-delimited word list. Default: data/lexicons/en.txt
  OUT          Output directory. Default: benchmark_runs/thread_scaling_TIMESTAMP
  MIN_THREADS  First thread count to test. Default: 1
  MAX_THREADS  Last thread count to test. Default: 4
  BUILD_DIR    CMake build directory. Default: build-release

Outputs:
  OUT/threads_N/turns.csv
  OUT/threads_N/games.csv
  OUT/thread_turn_averages.csv
  OUT/thread_scaling.svg
  OUT/index.html

The HTML graph has one line per thread count. X is turn number, and Y is
average best-move search time in milliseconds across the GAMES deterministic
games for that thread count.
USAGE
  exit 0
fi

GAMES="${GAMES:-50}"
BASE_SEED="${BASE_SEED:-1}"
MAX_TURNS="${MAX_TURNS:-500}"
LEXICON="${LEXICON:-data/lexicons/en.txt}"
OUT="${OUT:-benchmark_runs/thread_scaling_$(date +%Y%m%d_%H%M%S)}"
MIN_THREADS="${MIN_THREADS:-1}"
MAX_THREADS="${MAX_THREADS:-4}"
BUILD_DIR="${BUILD_DIR:-build-release}"

if (( MIN_THREADS < 1 )); then
  MIN_THREADS=1
fi
if (( MAX_THREADS > 4 )); then
  echo "[thread-scaling] move generator is capped at 4 workers; clamping MAX_THREADS to 4"
  MAX_THREADS=4
fi
if (( MIN_THREADS > MAX_THREADS )); then
  MIN_THREADS="$MAX_THREADS"
fi

cd "$REPO_ROOT"

cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --target greedy_benchmark
mkdir -p "$OUT"

for threads in $(seq "$MIN_THREADS" "$MAX_THREADS"); do
  run_out="$OUT/threads_$threads"
  echo "[thread-scaling] threads=$threads games=$GAMES out=$run_out"
  "$BUILD_DIR/greedy_benchmark" \
    --lexicon "$LEXICON" \
    --games "$GAMES" \
    --base-seed "$BASE_SEED" \
    --max-turns "$MAX_TURNS" \
    --threads "$threads" \
    --progress-every 0 \
    --turn-progress-every 0 \
    --out "$run_out"
done

PYTHONPYCACHEPREFIX="${PYTHONPYCACHEPREFIX:-/private/tmp/scrabble-engine-pyc}" \
  python3 scripts/plot_thread_scaling.py "$OUT" \
    --min-threads "$MIN_THREADS" \
    --max-threads "$MAX_THREADS"

echo "Thread scaling report: $OUT/index.html"
