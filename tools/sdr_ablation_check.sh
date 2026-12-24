#!/bin/sh
# v0.17pre 机制消融对照（精确记忆 / 结构原型 / 联想召回 / 极性反馈）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_ablation
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_ablation_test.c -lm
"$BIN"
echo 'PASS sdr_ablation（四项机制消融对照）'
