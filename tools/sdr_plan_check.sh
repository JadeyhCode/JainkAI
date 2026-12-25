#!/bin/sh
# v0.17pre M2：从在线交互自学动作模型并做多步目标规划
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_plan_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_plan_test.c -lm
"$BIN"
echo 'PASS sdr_plan（在线自学模型 / 贪心 1/5 vs 模型 5/5 / 消融不可达识别）'
