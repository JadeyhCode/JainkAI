#!/bin/sh
# v0.16c（原 v0.17h） 补丁上图 C 级自测：编译 + 运行（补丁在 C 图引擎里建成 typed graph/replay）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17patch_replay_test
LOG=${TMPDIR:-/tmp}/v17patch_replay_test.log
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/v17patch_replay.c -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -3 "$LOG"
[ "$rc" -eq 0 ]
echo 'PASS v17patch_replay（C 图引擎补丁上图 8/8）'
