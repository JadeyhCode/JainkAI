#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
out=$(python3 tools/v17lab.py --src tests/v17/hello.c --input '21
' --json)
printf '%s\n' "$out" | grep -q '"status": "ok"'
printf '%s\n' "$out" | grep -q '"stdout": "42\\n"'
out=$(python3 tools/v17lab.py --src tests/v17/bad.c --json) || true
printf '%s\n' "$out" | grep -q 'compile_error'
out=$(python3 tools/v17lab.py --src tests/v17/loop.c --timeout 0.3 --json) || true
printf '%s\n' "$out" | grep -q 'timeout'
out=$(python3 tools/v17lab.py --src tests/v17/nope.c --json) || true
printf '%s\n' "$out" | grep -q 'missing_src'
echo "PASS v17lab（ok/42、compile_error、timeout、missing_src）"
