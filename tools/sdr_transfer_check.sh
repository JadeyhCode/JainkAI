#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_transfer_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_transfer_test.c -lm
"$BIN" > /tmp/sdr_transfer_test.log 2>&1 || { cat /tmp/sdr_transfer_test.log; exit 1; }
grep -q 'PASS sdr_transfer' /tmp/sdr_transfer_test.log
CMDBIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$CMDBIN" main.c -lm
out=$(printf '::sdr sym xfer\n::quit\n' | "$CMDBIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym xfer done ok=1'
printf '%s\n' "$out" | grep -q 'transfer demo installed=1'
printf '%s\n' "$out" | grep -q 'transfer demo plan found=1'
echo 'PASS sdr_transfer（阶段 B 关系结构迁移：重命名映射 + 零矛盾校验 + 命令面）'
