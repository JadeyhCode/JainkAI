#!/bin/sh
# v0.17pre 最小验证：SDR 编码 + 稀疏联想记忆（无神经网络）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_am_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_am_test.c -lm
"$BIN"
echo 'PASS sdr_am（编码/联想/在线预测/部分线索）'
