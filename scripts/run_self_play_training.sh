#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
  cat <<'USAGE'
Generate stochastic self-play data and train the first Scrabble policy/value model.

Environment variables:
  GAMES       Self-play games to generate. Default: 100
  BASE_SEED   First game seed. Default: 1
  MAX_TURNS   Safety cap per game. Default: 500
  LEXICON     Word list path. Default: data/lexicons/en.txt
  OUT_DIR     Output directory. Default: training_runs/self_play_TIMESTAMP
  MOVE_THREADS
              Move generator worker threads. Default: 0
  CANDIDATES  Root placement candidates for stochastic search. Default: 20
  EXCHANGES   Exchange candidates for stochastic search. Default: 128
  SIMS        Stochastic simulations per move. Default: 200
  ROLLOUT_PLIES
              Greedy rollout plies per simulation. Default: 4
  SEARCH_SEED Stochastic search seed. Default: 1
  EPOCHS      Training epochs. Default: 5
  BATCH_SIZE  Training batch size. Default: 16
  HIDDEN      Model hidden width. Default: 256
  DEVICE      Training device: auto, cpu, mps, or cuda. Default: auto
  WANDB       Set to 1 to log training to Weights & Biases. Default: 0
  WANDB_PROJECT
              W&B project name. Default: scrabble-engine
  WANDB_ENTITY
              Optional W&B entity/team.
  WANDB_RUN_NAME
              Optional W&B run name.
  WANDB_RUN_ID
              Optional W&B run id, useful for resuming.
  WANDB_RESUME
              Optional W&B resume mode: allow, must, never, auto.
  WANDB_MODE  W&B mode: online, offline, or disabled. Default: W&B default

Outputs:
  OUT_DIR/examples.jsonl
  OUT_DIR/model.pt

Example:
  GAMES=10 SIMS=32 EPOCHS=2 ./scripts/run_self_play_training.sh
USAGE
  exit 0
fi

GAMES="${GAMES:-100}"
BASE_SEED="${BASE_SEED:-1}"
MAX_TURNS="${MAX_TURNS:-500}"
LEXICON="${LEXICON:-data/lexicons/en.txt}"
OUT_DIR="${OUT_DIR:-training_runs/self_play_$(date +%Y%m%d_%H%M%S)}"
MOVE_THREADS="${MOVE_THREADS:-0}"
CANDIDATES="${CANDIDATES:-20}"
EXCHANGES="${EXCHANGES:-128}"
SIMS="${SIMS:-200}"
ROLLOUT_PLIES="${ROLLOUT_PLIES:-4}"
SEARCH_SEED="${SEARCH_SEED:-1}"
EPOCHS="${EPOCHS:-5}"
BATCH_SIZE="${BATCH_SIZE:-16}"
HIDDEN="${HIDDEN:-256}"
DEVICE="${DEVICE:-auto}"
WANDB="${WANDB:-0}"
WANDB_PROJECT="${WANDB_PROJECT:-scrabble-engine}"
WANDB_ENTITY="${WANDB_ENTITY:-}"
WANDB_RUN_NAME="${WANDB_RUN_NAME:-}"
WANDB_RUN_ID="${WANDB_RUN_ID:-}"
WANDB_RESUME="${WANDB_RESUME:-}"
WANDB_MODE="${WANDB_MODE:-}"

cd "$REPO_ROOT"

cmake -S . -B build
cmake --build build --target self_play_data

mkdir -p "$OUT_DIR"
./build/self_play_data \
  --lexicon "$LEXICON" \
  --out "$OUT_DIR/examples.jsonl" \
  --games "$GAMES" \
  --base-seed "$BASE_SEED" \
  --max-turns "$MAX_TURNS" \
  --threads "$MOVE_THREADS" \
  --candidates "$CANDIDATES" \
  --exchanges "$EXCHANGES" \
  --sims "$SIMS" \
  --rollout-plies "$ROLLOUT_PLIES" \
  --search-seed "$SEARCH_SEED"

TRAIN_ARGS=(
  python3 python/train_scrabble_model.py
  --data "$OUT_DIR/examples.jsonl" \
  --out "$OUT_DIR/model.pt" \
  --epochs "$EPOCHS" \
  --batch-size "$BATCH_SIZE" \
  --hidden "$HIDDEN" \
  --device "$DEVICE"
)

if [[ "$WANDB" == "1" || "$WANDB" == "true" ]]; then
  TRAIN_ARGS+=(--wandb --wandb-project "$WANDB_PROJECT")
  if [[ -n "$WANDB_ENTITY" ]]; then
    TRAIN_ARGS+=(--wandb-entity "$WANDB_ENTITY")
  fi
  if [[ -n "$WANDB_RUN_NAME" ]]; then
    TRAIN_ARGS+=(--wandb-run-name "$WANDB_RUN_NAME")
  fi
  if [[ -n "$WANDB_RUN_ID" ]]; then
    TRAIN_ARGS+=(--wandb-id "$WANDB_RUN_ID")
  fi
  if [[ -n "$WANDB_RESUME" ]]; then
    TRAIN_ARGS+=(--wandb-resume "$WANDB_RESUME")
  fi
  if [[ -n "$WANDB_MODE" ]]; then
    TRAIN_ARGS+=(--wandb-mode "$WANDB_MODE")
  fi
fi

"${TRAIN_ARGS[@]}"

echo "Training data: $OUT_DIR/examples.jsonl"
echo "Model: $OUT_DIR/model.pt"
