#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_config_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_config_test.c -lm
"$BIN" > /tmp/sdr_config_test.log 2>&1 || { cat /tmp/sdr_config_test.log; exit 1; }
grep -q 'PASS sdr_config' /tmp/sdr_config_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr config\n::quit\n' | "$CMDBIN" --model model.bin --sdr-exp-depth 3 --sdr-exp-states 128 --sdr-exp-hypotheses 8 2>&1)
printf '%s\n' "$out" | grep -q 'exp_depth=3 exp_states=128 exp_hypotheses=8'
out=$(printf '::sdr sym exp\n::quit\n' | "$CMDBIN" --model model.bin --sdr-exp-hypotheses 1 2>&1)
printf '%s\n' "$out" | grep -q 'exp demo hypotheses=1'
echo 'PASS sdr_config（启动参数：默认值/覆盖/夹取/非法值/命令面）'
