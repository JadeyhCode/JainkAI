#!/bin/sh
# v0.17pre 高频二元组概念级预测（如实记录低于词级）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_hier_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_hier_test.c -lm
"$BIN"
echo 'PASS sdr_hier（高频概念层预测，低于词级基线）'
