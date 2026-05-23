#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
  cat <<'USAGE'
Run deterministic Greedy Bot 1 vs Greedy Bot 2 benchmark games.

Environment variables:
  GAMES       Number of games to run. Default: 1000
  BASE_SEED   Seed for game 0. Game N uses BASE_SEED + N. Default: 1
  MAX_TURNS   Safety cap per game. Default: 500
  LEXICON     Newline-delimited word list. Default: data/lexicons/en.txt
  OUT         Output directory. Default: benchmark_runs/greedy_TIMESTAMP
  TURN_PROGRESS_EVERY
              Print verbose per-turn state every N turns. 0 disables. Default: 0
  GAME_PROGRESS_EVERY
              Update the progress bar every N games. 0 disables. Default: 1
  MOVE_THREADS
              Move generator worker threads. Capped at 4. 0 auto. Default: 0

Outputs:
  OUT/turns.csv
  OUT/games.csv
  OUT/index.html

Examples:
  GAMES=5 MAX_TURNS=50 ./scripts/run_greedy_benchmark.sh
  GAMES=1000 BASE_SEED=1 LEXICON=data/lexicons/en.txt ./scripts/run_greedy_benchmark.sh
USAGE
  exit 0
fi

GAMES="${GAMES:-1000}"
BASE_SEED="${BASE_SEED:-1}"
MAX_TURNS="${MAX_TURNS:-500}"
LEXICON="${LEXICON:-data/lexicons/en.txt}"
OUT="${OUT:-benchmark_runs/greedy_$(date +%Y%m%d_%H%M%S)}"
TURN_PROGRESS_EVERY="${TURN_PROGRESS_EVERY:-0}"
GAME_PROGRESS_EVERY="${GAME_PROGRESS_EVERY:-1}"
MOVE_THREADS="${MOVE_THREADS:-0}"

cd "$REPO_ROOT"

cmake -S . -B build
cmake --build build --target greedy_benchmark
./build/greedy_benchmark \
  --lexicon "$LEXICON" \
  --games "$GAMES" \
  --base-seed "$BASE_SEED" \
  --max-turns "$MAX_TURNS" \
  --threads "$MOVE_THREADS" \
  --turn-progress-every "$TURN_PROGRESS_EVERY" \
  --progress-every "$GAME_PROGRESS_EVERY" \
  --out "$OUT"

PYTHONPYCACHEPREFIX="${PYTHONPYCACHEPREFIX:-/private/tmp/scrabble-engine-pyc}" \
  python3 scripts/plot_benchmark.py "$OUT"

echo "Benchmark report: $OUT/index.html"
