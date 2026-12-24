#!/bin/sh
# v0.17pre 真实文本在线下一词预测（上下文窗口）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_text_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_text_test.c -lm
"$BIN"
echo 'PASS sdr_text（真实文本上下文预测）'
