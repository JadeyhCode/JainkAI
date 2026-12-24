#!/bin/sh
# v0.17pre 阶段二：结构迁移 + 关系重命名 + 精确记忆消融对照
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_discover_transfer_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_discover_transfer_test.c -lm
"$BIN"
echo 'PASS sdr_discover_transfer（新对象迁移 / 关系重命名 / 消融对照）'
