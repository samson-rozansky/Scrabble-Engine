#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

if [[ -z "${PYTHONPYCACHEPREFIX:-}" ]]; then
  export PYTHONPYCACHEPREFIX="/private/tmp/scrabble-engine-pyc"
fi

cd "$REPO_ROOT"
exec python3 python/scrabble_web_gui.py "$@"

