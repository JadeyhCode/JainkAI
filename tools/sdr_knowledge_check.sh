#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_knowledge_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_knowledge_test.c -lm
"$BIN" > /tmp/sdr_knowledge_test.log 2>&1 || { cat /tmp/sdr_knowledge_test.log; exit 1; }
grep -q 'PASS sdr_knowledge' /tmp/sdr_knowledge_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym knowledge\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym knowledge done ok=1'
printf '%s\n' "$out" | grep -q 'knowledge demo entries='
echo 'PASS sdr_knowledge（第七层：知识体系 + 命令面）'
