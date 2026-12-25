#!/bin/sh
# v0.17pre 统一闭环动态适应（台账对账→偏差重规划→在线吸收新规则）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_closed_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_closed_test.c -lm
"$BIN"
echo 'PASS sdr_closed（环境漂移台账捕获→在线重规划恢复→二次执行零重规划）'
