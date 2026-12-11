#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v19ledger-$$.db; rm -f "$DB"*
python3 tools/v19knowledge.py "$DB" add --kind fact --statement '2+2=4' --evidence 'printf 4' --expect 4 >/dev/null
rc=$?; [ "$rc" -eq 0 ]
python3 tools/v19knowledge.py "$DB" add --kind fact --statement '2+2=4' --evidence 'printf 4' --expect 4 | grep -q '"duplicate"'
python3 tools/v19knowledge.py "$DB" stats | grep -q '"knowledge": 1'
python3 tools/v19knowledge.py "$DB" audit | grep -q '"audit": "pass"'
python3 tools/v19knowledge.py "$DB" checkpoint c1 >/dev/null
rm -f "$DB"*
echo 'PASS v19ledger (verified/duplicate/audit/checkpoint)'
