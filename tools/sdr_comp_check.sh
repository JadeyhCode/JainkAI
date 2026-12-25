#!/bin/sh
# v0.17pre 组合编码 + 未见词分类
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_comp_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_comp_test.c -lm
"$BIN"
echo 'PASS sdr_comp（组合编码 / 共享字符相似 / 未见词分类）'
