#!/bin/sh
# v0.17pre 逻辑查询：枚举全部解（findall），确定、去重、不猜
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_query_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_query_test.c -lm
"$BIN"
echo 'PASS sdr_query（findall 全解 / 去重 / 无解不猜）'
