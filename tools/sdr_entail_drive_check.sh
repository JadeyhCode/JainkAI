#!/bin/sh
# v0.17pre 阶段一：联想召回驱动候选选择（top-K 预算、不扫描全表）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_entail_drive
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_entail_drive_test.c -lm
"$BIN"
echo 'PASS sdr_entail_drive（联想召回驱动 / 多后继 / top-K 预算 / 无全表扫描）'
