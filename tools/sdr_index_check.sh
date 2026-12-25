#!/bin/sh
# v0.17pre 阶段一：关系索引 + 增量前向链
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_index_test
gcc -std=c11 -O2 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_index_test.c -lm
"$BIN"
echo 'PASS sdr_index（增量链 / 与全量一致 / 重复观察去重 / 矛盾检出）'
