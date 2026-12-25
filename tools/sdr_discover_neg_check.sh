#!/bin/sh
# v0.17pre 阶段二：反例修正与置信度漂移
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_discover_neg
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_discover_neg_test.c -lm
"$BIN"
echo 'PASS sdr_discover_neg（反例累计 / 置信度下降 / 保留旧经验）'
