#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_experiment_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_experiment_test.c -lm
"$BIN" > /tmp/sdr_experiment_test.log 2>&1 || { cat /tmp/sdr_experiment_test.log; exit 1; }
grep -q 'PASS sdr_experiment' /tmp/sdr_experiment_test.log
# 端到端命令面：::sdr sym exp 打印竞争假设、淘汰过程与最终假设
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym exp\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym exp done ok=1'
printf '%s\n' "$out" | grep -q 'exp demo hypotheses=[2-9]'
printf '%s\n' "$out" | grep -q 'exp demo rounds=[1-9]'
echo 'PASS sdr_experiment（阶段 A 自主辨别实验：竞争假设 + 预测淘汰 + 命令面）'
