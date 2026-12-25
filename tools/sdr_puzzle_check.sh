#!/bin/sh
# v0.17pre 多规则亲属推理（纯逻辑结构，不涉及语言）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_puzzle_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_puzzle_test.c -lm
"$BIN"
echo 'PASS sdr_puzzle（多规则叠加 / 三前提 / 四前提 / 查询枚举）'
