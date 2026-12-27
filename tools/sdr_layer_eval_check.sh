#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_layer_eval
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_layer_eval.c -lm
"$BIN" > /tmp/sdr_layer_eval.log 2>&1 || { cat /tmp/sdr_layer_eval.log; exit 1; }
grep -q 'PASS sdr_layer_eval' /tmp/sdr_layer_eval.log
echo 'PASS sdr_layer_eval（第五至七层：20 配对种子概念形成 / 元学习消融 / 知识检索与依赖追踪）'
