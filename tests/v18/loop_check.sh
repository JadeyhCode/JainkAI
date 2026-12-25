#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
DB=/tmp/v18loop-$$.db; rm -f "$DB"*; rm -rf /tmp/v18mut-$$
out=$(python3 tools/v18loop.py --db "$DB" --max 8 --outdir /tmp/v18mut-$$)
printf '%s\n' "$out" | grep -q '"verified": 7'
printf '%s\n' "$out" | grep -q '"edges_attempted": 49'
python3 tools/v18store.py "$DB" audit | grep -q '"audit": "pass"'
rm -f "$DB"*; rm -rf /tmp/v18mut-$$
echo 'PASS v18loop (8 mutations -> 7 verified repairs -> 49 edges)'
