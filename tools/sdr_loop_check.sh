#!/bin/sh
# v0.17pre M3：闭环统一验收（因果+规划+宏概念+元认知台账）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_loop_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_loop_test.c -lm
"$BIN"
echo 'PASS sdr_loop（闭环规划 8/8 vs 贪心 1/8 + 宏压缩 + 台账修正）'
