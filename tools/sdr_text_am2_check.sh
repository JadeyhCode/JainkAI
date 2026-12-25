#!/bin/sh
# v0.17pre 真实文本 + am2 后端
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_text_am2_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_text_am2_test.c -lm
"$BIN"
echo 'PASS sdr_text_am2（真实文本 34% 在线预测）'
