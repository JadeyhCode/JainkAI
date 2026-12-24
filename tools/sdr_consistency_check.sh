#!/bin/sh
# v0.17pre 逻辑一致性检查（P 与 ~P 同时存在即冲突）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_consistency_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_consistency_test.c -lm
"$BIN"
echo 'PASS sdr_consistency（矛盾检出 / 重复断言不算矛盾）'
