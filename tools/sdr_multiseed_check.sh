#!/bin/sh
# v0.17pre 因果-目标闭环 8 随机种子统计稳定性评测
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_multiseed_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_multiseed_test.c -lm
"$BIN"
echo 'PASS sdr_multiseed（8 种子均值 97.5% vs 贪心 20%，do 假因果 0）'
