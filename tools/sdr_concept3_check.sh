#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_concept3_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_concept3_test.c -lm
"$BIN" > /tmp/sdr_concept3_test.log 2>&1 || { cat /tmp/sdr_concept3_test.log; exit 1; }
grep -q 'PASS sdr_concept3' /tmp/sdr_concept3_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym concept\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym concept done ok=1'
printf '%s\n' "$out" | grep -q 'concept demo generated=[0-9]'
echo 'PASS sdr_concept3（第五层：自主概念形成 + 命令面）'
