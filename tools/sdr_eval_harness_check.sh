#!/bin/sh
# v0.17pre 无语言可控逻辑世界评测（留出 + 消融）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_eval_harness
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_eval_harness_test.c -lm
"$BIN"
echo 'PASS sdr_eval_harness（12 训练 / 24 留出 / 精确记忆消融）'
