#!/bin/sh
# v0.17pre 逻辑核心边界/畸形输入健壮性
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_logic_edges_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_logic_edges_test.c -lm
"$BIN"
echo 'PASS sdr_logic_edges（畸形输入 / 元数超限 / 变量未定义 / 容量上限）'
