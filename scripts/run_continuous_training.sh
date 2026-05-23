#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
  cat <<'USAGE'
Continuously generate self-play data and keep training until stopped.

Stop conditions:
  - Press Ctrl-C in the terminal running this script.
  - Or create STOP_FILE, default OUT_DIR/STOP.

Environment variables:
  OUT_DIR       Output directory. Default: training_runs/continuous_TIMESTAMP
  STOP_FILE     Stop-file path. Default: OUT_DIR/STOP
  LEXICON       Word list path. Default: data/lexicons/en.txt
  GAMES_PER_ITER
                Self-play games per iteration. Default: 10
  EPOCHS_PER_ITER
                Training epochs per iteration. Default: 1
  BASE_SEED     First self-play seed. Default: 1
  MAX_TURNS     Safety cap per game. Default: 500
  MOVE_THREADS  Move generator worker threads. Default: 0
  CANDIDATES    Root placement candidates. Default: 20
  EXCHANGES     Exchange candidates. Default: 128
  SIMS          Stochastic simulations per move. Default: 64
  ROLLOUT_PLIES Greedy rollout plies per simulation. Default: 2
  SEARCH_SEED   Search seed. Default: 1
  BATCH_SIZE    Training batch size. Default: 16
  HIDDEN        Model hidden width. Default: 256
  DEVICE        Training device: auto, cpu, mps, cuda. Default: auto
  WANDB         Set to 1 to log to W&B. Default: 1
  WANDB_PROJECT W&B project. Default: scrabble-engine
  WANDB_ENTITY  Optional W&B entity/team.
  WANDB_RUN_NAME
                W&B run name. Default: continuous-training
  WANDB_RUN_ID  W&B run id for resume. Default: continuous-training
  WANDB_MODE    W&B mode: online, offline, disabled. Default: W&B default

Outputs:
  OUT_DIR/examples.jsonl
  OUT_DIR/model.pt
  OUT_DIR/iter_NNNNNN/examples.jsonl

Example:
  GAMES_PER_ITER=5 SIMS=32 EPOCHS_PER_ITER=1 ./scripts/run_continuous_training.sh
USAGE
  exit 0
fi

OUT_DIR="${OUT_DIR:-training_runs/continuous_$(date +%Y%m%d_%H%M%S)}"
STOP_FILE="${STOP_FILE:-$OUT_DIR/STOP}"
LEXICON="${LEXICON:-data/lexicons/en.txt}"
GAMES_PER_ITER="${GAMES_PER_ITER:-10}"
EPOCHS_PER_ITER="${EPOCHS_PER_ITER:-1}"
BASE_SEED="${BASE_SEED:-1}"
MAX_TURNS="${MAX_TURNS:-500}"
MOVE_THREADS="${MOVE_THREADS:-0}"
CANDIDATES="${CANDIDATES:-20}"
EXCHANGES="${EXCHANGES:-128}"
SIMS="${SIMS:-64}"
ROLLOUT_PLIES="${ROLLOUT_PLIES:-2}"
SEARCH_SEED="${SEARCH_SEED:-1}"
BATCH_SIZE="${BATCH_SIZE:-16}"
HIDDEN="${HIDDEN:-256}"
DEVICE="${DEVICE:-auto}"
WANDB="${WANDB:-1}"
WANDB_PROJECT="${WANDB_PROJECT:-scrabble-engine}"
WANDB_ENTITY="${WANDB_ENTITY:-}"
WANDB_RUN_NAME="${WANDB_RUN_NAME:-continuous-training}"
WANDB_RUN_ID="${WANDB_RUN_ID:-continuous-training}"
WANDB_MODE="${WANDB_MODE:-}"

cd "$REPO_ROOT"
mkdir -p "$OUT_DIR"

cmake -S . -B build
cmake --build build --target self_play_data

CUMULATIVE_EXAMPLES="$OUT_DIR/examples.jsonl"
MODEL_PATH="$OUT_DIR/model.pt"
touch "$CUMULATIVE_EXAMPLES"

iteration=1
while [[ ! -f "$STOP_FILE" ]]; do
  iter_name="$(printf "iter_%06d" "$iteration")"
  iter_dir="$OUT_DIR/$iter_name"
  iter_examples="$iter_dir/examples.jsonl"
  mkdir -p "$iter_dir"

  seed=$((BASE_SEED + (iteration - 1) * GAMES_PER_ITER))
  echo "[continuous] iteration=$iteration seed=$seed games=$GAMES_PER_ITER"

  ./build/self_play_data \
    --lexicon "$LEXICON" \
    --out "$iter_examples" \
    --games "$GAMES_PER_ITER" \
    --base-seed "$seed" \
    --max-turns "$MAX_TURNS" \
    --threads "$MOVE_THREADS" \
    --candidates "$CANDIDATES" \
    --exchanges "$EXCHANGES" \
    --sims "$SIMS" \
    --rollout-plies "$ROLLOUT_PLIES" \
    --search-seed "$SEARCH_SEED"

  cat "$iter_examples" >> "$CUMULATIVE_EXAMPLES"

  train_args=(
    python3 python/train_scrabble_model.py
    --data "$CUMULATIVE_EXAMPLES"
    --out "$MODEL_PATH"
    --resume "$MODEL_PATH"
    --epochs "$EPOCHS_PER_ITER"
    --batch-size "$BATCH_SIZE"
    --hidden "$HIDDEN"
    --device "$DEVICE"
  )

  if [[ "$WANDB" == "1" || "$WANDB" == "true" ]]; then
    train_args+=(--wandb --wandb-project "$WANDB_PROJECT" --wandb-run-name "$WANDB_RUN_NAME" --wandb-id "$WANDB_RUN_ID" --wandb-resume allow)
    if [[ -n "$WANDB_ENTITY" ]]; then
      train_args+=(--wandb-entity "$WANDB_ENTITY")
    fi
    if [[ -n "$WANDB_MODE" ]]; then
      train_args+=(--wandb-mode "$WANDB_MODE")
    fi
  fi

  "${train_args[@]}"

  echo "[continuous] completed iteration=$iteration model=$MODEL_PATH"
  iteration=$((iteration + 1))
done

echo "[continuous] stop file found: $STOP_FILE"
