#!/bin/sh
# v0.17pre 第二轮对照：新主体用自己的版本空间选样 vs learn.h active
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/head_to_head2_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/head_to_head2_test.c -lm
"$BIN"
echo 'PASS head_to_head2（独立选样对照完成）'
