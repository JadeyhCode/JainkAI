#!/bin/sh
# v0.17pre 阶段二：无标签观察 → 自主发现结构假设 + 独立窗口预测核验
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_discover_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_discover_test.c -lm
"$BIN"
echo 'PASS sdr_discover（无标签发现 / 反合一 / 独立核验 / 缺失不当否定 / 不写回）'
