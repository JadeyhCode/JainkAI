#!/bin/sh
# v0.17pre 逻辑核心：逻辑结构 SDR + 联想检索 + 合一推理（语言不是核心）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_logic_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_logic_test.c -lm
"$BIN"
echo 'PASS sdr_logic（逻辑结构编码 / alpha 等价 / 联想检索 + 合一 / 在线学习）'
