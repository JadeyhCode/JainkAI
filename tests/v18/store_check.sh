#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v18store-$$.db; rm -f "$DB"*
python3 tools/v18store.py "$DB" init >/dev/null
python3 tools/v18store.py "$DB" add-edge a b rel | grep -q '"inserted": true'
python3 tools/v18store.py "$DB" add-edge a b rel | grep -q '"inserted": false'
python3 tools/v18store.py "$DB" add-edge a c rel2 >/dev/null
python3 tools/v18store.py "$DB" stats | grep -q '"edges": 2'
python3 tools/v18store.py "$DB" audit | grep -q '"audit": "pass"'
python3 tools/v18store.py "$DB" checkpoint c1 | grep -q '"checkpoint": "c1"'
printf 'x1\ty\tk\nx2\ty\tk\nx1\ty\tk\n' > /tmp/v18-bulk-$$.txt
python3 tools/v18store.py "$DB" bulk /tmp/v18-bulk-$$.txt >/dev/null
python3 tools/v18store.py "$DB" stats | grep -q '"edges": 4'
rm -f "$DB"* /tmp/v18-bulk-$$.txt
echo 'PASS v18store (unique/audit/checkpoint/bulk)'
