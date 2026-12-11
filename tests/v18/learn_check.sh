#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
D=/tmp/v18learn-$$; rm -rf "$D"; mkdir -p "$D"
python3 tools/v18learn.py "$D/v18.db" --target 10000 --nodes 200 >/dev/null
python3 tools/v18store.py "$D/v18.db" stats | grep -q '"edges": 10000'
python3 tools/v18store.py "$D/v18.db" audit | grep -q '"audit": "pass"'
rm -rf "$D"
echo 'PASS v18learn (recursive closure 10k, audit)'
