#!/bin/sh
# v0.17pre 多跳中介因果分解
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_mediate_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_mediate_test.c -lm
"$BIN"
echo 'PASS sdr_mediate（完全中介/部分中介/fork混杂/多中介竞争）'
