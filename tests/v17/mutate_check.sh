#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
rm -rf tests/v17/mut
out=$(python3 tools/v17mutate.py --src tests/v17/bug_sum.c --outdir tests/v17/mut --max 8)
printf '%s\n' "$out" | grep -q '"variants": 8'
n=$(find tests/v17/mut -name '*.c' | wc -l | tr -d ' ')
[ "$n" -eq 8 ]
# 至少一个变异能编译
ok=0
for f in tests/v17/mut/*.c; do
  if python3 tools/v17lab.py --src "$f" --input '5
' --json 2>/dev/null | grep -q '"status": "ok"'; then ok=1; break; fi
done
[ "$ok" -eq 1 ]
echo 'PASS v17mutate (8 variants, at least one compiles)'
