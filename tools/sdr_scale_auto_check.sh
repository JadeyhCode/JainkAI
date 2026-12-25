#!/bin/sh
# v0.17pre 规模化：自动发现窗口扩展性 + 增量推理 100 条边
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_scale_auto
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_scale_auto_test.c -lm
"$BIN"
echo 'PASS sdr_scale_auto（16/32/48 窗口发现 / 100 边增量推理 / 内存 < 8MB）'
