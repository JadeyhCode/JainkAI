#!/bin/sh
# v0.17pre 联想蕴含：前提结构 -> 结论结构 的联想学习 + 确定性合一校验
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_entail_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_entail_test.c -lm
"$BIN"
echo 'PASS sdr_entail（联想学蕴含 + 合一校验 + 在线补学）'
