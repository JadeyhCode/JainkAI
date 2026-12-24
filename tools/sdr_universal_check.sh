#!/bin/sh
# v0.17pre 通用性：同一机制处理预测/分类/补全/检索（无任务专用规则）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_universal
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_universal_test.c -lm
"$BIN"
echo 'PASS sdr_universal（预测 / 分类 / 补全 / 检索，同一机制）'
