#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_eval_ablation
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_eval_ablation.c -lm
"$BIN" > /tmp/sdr_eval_ablation.log 2>&1 || { cat /tmp/sdr_eval_ablation.log; exit 1; }
grep -q 'PASS sdr_eval_ablation' /tmp/sdr_eval_ablation.log
echo 'PASS sdr_eval_ablation（20 配对种子：主动辨别消融、语言无关、四组迁移、死记基线、规模测试）'
