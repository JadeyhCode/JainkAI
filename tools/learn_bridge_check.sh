#!/bin/sh
# v0.16c 学习结果 → Horn 事实/规则 + typed graph 节点（C 级自测）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17learn_bridge_test
LOG=${TMPDIR:-/tmp}/v17learn_bridge_test.log
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/learn_bridge_test.c -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -3 "$LOG"
[ "$rc" -eq 0 ]
echo 'PASS learnbridge（学习规则进 Horn 前向链 + 图溯源 + 幂等导出）'
