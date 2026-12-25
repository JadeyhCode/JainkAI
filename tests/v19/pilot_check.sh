#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v19pilot-$$.db; rm -f "$DB"*; rm -rf /tmp/v19pilot-$$
out=$(python3 tools/v19pilot.py "$DB" --max 8 --outdir /tmp/v19pilot-$$)
printf '%s\n' "$out" | grep -q '"new_learned": 7'
python3 tools/v19knowledge.py "$DB" audit | grep -q '"audit": "pass"'
rm -f "$DB"*; rm -rf /tmp/v19pilot-$$
echo 'PASS v19pilot (8 mutations -> 7 evidenced skills)'
