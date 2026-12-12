#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v19bulk-$$.db; rm -f "$DB"*
out=$(python3 tools/v19bulk.py "$DB" --n 200 --jobs 4 --batch 200 --report 200)
printf '%s\n' "$out" | grep -q '"new": 200'
python3 tools/v19knowledge.py "$DB" audit | grep -q '"audit": "pass"'
id=$(python3 - "$DB" <<'PY'
import sqlite3,sys
c=sqlite3.connect(sys.argv[1]); print(c.execute('select id from knowledge limit 1').fetchone()[0])
PY
)
python3 tools/v19rerun.py --db "$DB" --id "$id" >/dev/null
rm -f "$DB"*
echo 'PASS v19bulk (200 streamed/verified skills; rerun evidence)'
