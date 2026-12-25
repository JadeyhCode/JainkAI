#!/bin/sh
# v0.17pre 因果-目标闭环基线与机制消融评测
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_loop_eval_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_loop_eval_test.c -lm
"$BIN"
echo 'PASS sdr_loop_eval（被动/贪心/随机基线 + 干预因果 + 规划消融 + 资源）'
