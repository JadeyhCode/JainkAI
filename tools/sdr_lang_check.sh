#!/bin/sh
# v0.17pre 语言输出层：逻辑结论 → 模板句子（外围，不参与学习）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_lang_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_lang_test.c -lm
"$BIN"
echo 'PASS sdr_lang（逻辑结论 → 语言输出层，无模板退回逻辑写法）'
