#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v18tasks-$$.db; rm -f "$DB"*
out=$(python3 tools/v18tasks.py --db "$DB")
printf '%s\n' "$out" | grep -q '"tasks_verified": 2'
printf '%s\n' "$out" | grep -q '"edges_total": 14'
python3 tools/v18store.py "$DB" audit | grep -q '"audit": "pass"'
rm -f "$DB"*
echo 'PASS v18tasks (2 verified repairs, 14 trajectory edges, audit pass)'
