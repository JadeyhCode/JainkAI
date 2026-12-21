#!/bin/sh
# v0.16c（原 v0.17l） 自动补丁 → gimprove 闸门自测（C 级）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17improve_test
LOG=${TMPDIR:-/tmp}/v17improve_test.log
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/v17improve.c -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -3 "$LOG"
[ "$rc" -eq 0 ]
grep -q '10 过 / 0 红' "$LOG"
echo 'PASS v17improve（自动补丁经 gimprove 闸门 10/10）'
