#!/bin/sh
# v0.16c（原 v0.17i） 图上补丁 rewrite 执行自测（C 级）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17rw_exec_test
LOG=${TMPDIR:-/tmp}/v17rw_exec_test.log
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/v17rw_exec.c -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -3 "$LOG"
[ "$rc" -eq 0 ]
echo 'PASS v17rw（图上补丁 rewrite 执行 10/10）'
