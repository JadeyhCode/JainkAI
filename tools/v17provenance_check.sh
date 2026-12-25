#!/bin/sh
# v0.16c（原 v0.17m） 答案→来源图证明链自测（C 级）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17prov_test
LOG=${TMPDIR:-/tmp}/v17prov_test.log
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/v17provenance.c -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -4 "$LOG"
[ "$rc" -eq 0 ]
grep -q '支持事实=3' "$LOG"
grep -q '图中输入子句=3' "$LOG"
grep -q '\[FACT\] c0_1 : P(a)' "$LOG"
echo 'PASS v17provenance（结论→3 个支持事实，端到端来源）'
