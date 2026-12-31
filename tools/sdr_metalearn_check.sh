#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_metalearn_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_metalearn_test.c -lm
"$BIN" > /tmp/sdr_metalearn_test.log 2>&1 || { cat /tmp/sdr_metalearn_test.log; exit 1; }
grep -q 'PASS sdr_metalearn' /tmp/sdr_metalearn_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym meta\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym meta done ok=1'
printf '%s\n' "$out" | grep -q 'metalearn demo success_rate='
echo 'PASS sdr_metalearn（第六层：自主改进学习方法 + 命令面）'
