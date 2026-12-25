#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v19cur-$$.db; D=/tmp/v19cur-$$; rm -f "$DB"*; rm -rf "$D"
out=$(python3 tools/v19curriculum.py "$DB" --n 20 --jobs 4 --dir "$D")
printf '%s\n' "$out" | grep -q '"learned_new": 20'
python3 tools/v19knowledge.py "$DB" audit | grep -q '"audit": "pass"'
rm -f "$DB"*; rm -rf "$D"
echo 'PASS v19curriculum (20 tasks -> 20 evidenced skills)'
