#!/bin/sh
# v0.17pre 阶段三：动态状态变化学习（未见初态预测 + 临时模拟）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_dynamics_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_dynamics_test.c -lm
"$BIN"
echo 'PASS sdr_dynamics（未见初态预测 / 动作区分 / 临时模拟 / 可见范围边界）'
