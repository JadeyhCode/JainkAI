#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
out=$(python3 tools/v17debug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --max 80)
printf '%s\n' "$out" | grep -q '"status": "fixed"'
printf '%s\n' "$out" | grep -q '"insert": "="'
out=$(python3 tools/v17debug.py --src tests/v17/bug_sum.c --input '5
' --want 15)
printf '%s\n' "$out" | grep -q '"status": "already_ok"'
out=$(python3 tools/v17debug.py --src tests/v17/bug_square.c --input '21
' --want 42 --max 400)
printf '%s\n' "$out" | grep -q '"status": "fixed"'
out=$(python3 tools/v17debug.py --src tests/v17/bad.c --input '' --want 0) || true
printf '%s\n' "$out" | grep -q '"status": "not_fixed"'
echo 'PASS v17debug (fixed/already_ok/transfer/not_fixed)'
