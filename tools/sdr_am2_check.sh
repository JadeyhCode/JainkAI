#!/bin/sh
# v0.17pre 倒排索引关联记忆（规模化）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_am2_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_am2_test.c -lm
"$BIN"
echo 'PASS sdr_am2（倒排索引召回 + 1 万条规模）'
