#!/bin/sh
# v0.17pre 阶段二：匿名逻辑概念（提升 / 实例化 / 复用 / 效用 / 分裂）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_concept2_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_concept2_test.c -lm
"$BIN"
echo 'PASS sdr_concept2（匿名概念 / 实例化 / 复用 / 效用 / 分裂）'
