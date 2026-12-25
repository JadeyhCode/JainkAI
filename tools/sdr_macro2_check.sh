#!/bin/sh
# v0.17pre 宏概念自动归纳与效用淘汰（12 状态位深目标）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_macro2_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_macro2_test.c -lm
"$BIN"
echo 'PASS sdr_macro2（自动归纳/效用淘汰/深度2找到12原子步解）'
