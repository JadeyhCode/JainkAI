#!/bin/sh
# v0.17pre lr_derive 检索与子集上下文回归
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_derive_regress
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_derive_regress_test.c -lm
"$BIN"
echo 'PASS sdr_derive_regress（阈值误拒修复 / 子集上下文 / 前提数分层）'
