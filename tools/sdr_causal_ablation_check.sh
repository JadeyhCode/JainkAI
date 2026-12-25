#!/bin/sh
# v0.17pre 因果-目标闭环机制消融矩阵
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_causal_ablation_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_causal_ablation_test.c -lm
"$BIN"
echo 'PASS sdr_causal_ablation（禁用干预/禁用模型/禁用概念层消融）'
