#!/bin/sh
# v0.17pre 在线序列预测：流式学习、二遍显著提升、抗干扰
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_seq_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_seq_test.c -lm
"$BIN"
echo 'PASS sdr_seq（在线流式学习 + 抗干扰）'
