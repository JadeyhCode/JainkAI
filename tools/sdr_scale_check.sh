#!/bin/sh
# v0.17pre 规模化实测：内存、学习/检索耗时、行占用
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_scale_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_scale_test.c -lm
"$BIN"
echo 'PASS sdr_scale（记录维度/内存/耗时）'
