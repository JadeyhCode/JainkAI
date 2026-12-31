#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_ongoing_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_ongoing_test.c -lm
"$BIN" > /tmp/sdr_ongoing_test.log 2>&1 || { cat /tmp/sdr_ongoing_test.log; exit 1; }
grep -q 'PASS sdr_ongoing' /tmp/sdr_ongoing_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym ongoing\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym ongoing done ok=1'
printf '%s\n' "$out" | grep -q 'ongoing demo versions=[2-9]'
echo 'PASS sdr_ongoing（阶段 C 部分可观测与变化环境：版本分裂 + 旧情境恢复 + 遮挡不误判）'
