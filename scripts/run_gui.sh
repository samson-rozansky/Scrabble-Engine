#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

# Some macOS shells/apps can expose the OS version through compatibility mode,
# which makes Apple's Python abort before the GUI script gets a chance to run.
export SYSTEM_VERSION_COMPAT=0

if [[ -z "${PYTHONPYCACHEPREFIX:-}" ]]; then
  export PYTHONPYCACHEPREFIX="/private/tmp/scrabble-engine-pyc"
fi

cd "$REPO_ROOT"
exec python3 python/scrabble_gui.py "$@"

