#!/bin/sh
# v0.17pre 逻辑核心规模化：多规则检索、传递闭包、常量规则
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_logic_scale_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_logic_scale_test.c -lm
"$BIN"
echo 'PASS sdr_logic_scale（100 规则检索 / 传递闭包 / 常量规则）'
