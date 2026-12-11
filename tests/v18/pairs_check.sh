#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
D=/tmp/v18pairs-$$; rm -rf "$D"; mkdir -p "$D"
python3 tools/v18learn_pairs.py "$D/v18.db" --target 100000 --nodes 500 --batch 20000 >/dev/null
python3 tools/v18store.py "$D/v18.db" stats | grep -q '"edges": 100000'
python3 tools/v18store.py "$D/v18.db" audit | grep -q '"audit": "pass"'
rm -rf "$D"
echo 'PASS v18pairs (100k, unique, audit)'
