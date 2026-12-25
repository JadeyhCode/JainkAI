#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v19tr-$$.db; D=/tmp/v19tr-$$; rm -f "$DB"*; rm -rf "$D"
out=$(python3 tools/v19transfer.py "$DB" --n 20 --jobs 4 --dir "$D" --learn-db /nonexistent)
printf '%s\n' "$out" | grep -q '"learned_new": 20'
python3 tools/v19knowledge.py "$DB" audit | grep -q '"audit": "pass"'
rm -f "$DB"*; rm -rf "$D"
echo 'PASS v19transfer (20 tasks -> 20 learned-rule skills)'
