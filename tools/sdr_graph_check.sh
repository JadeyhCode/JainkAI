#!/bin/sh
# v0.17pre SDR 概念写入图验证
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_graph_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_graph_test.c -lm
"$BIN"
echo 'PASS sdr_graph（概念节点写入 typed graph）'
