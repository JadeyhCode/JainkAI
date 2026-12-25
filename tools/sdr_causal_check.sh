#!/bin/sh
# v0.17pre M1：主动干预与因果归因（伪相关剔除）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_causal_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_causal_test.c -lm
"$BIN"
echo 'PASS sdr_causal（主动干预剔除伪相关 / 6 真因果全召回 / 0 假边误报）'
