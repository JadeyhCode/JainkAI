#!/bin/sh
# v0.17pre 逻辑库持久化（规则 + 事实，跨进程一致）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_logic_persist_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_logic_persist_test.c -lm
"$BIN"
echo 'PASS sdr_logic_persist（保存/加载/推理一致/坏文件不破坏）'
