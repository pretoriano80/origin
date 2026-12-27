#!/bin/bash
# tests/scriptsafe/run.sh: no script may delete a folder it was not given. It only reads the scripts, it runs none of them
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
python3 -I "$ROOT/tests/scriptsafe/check.py" "$ROOT"
