#!/bin/sh
# v0.17pre 从逻辑实例归纳规则（反合一 LGG，不搜索假设空间）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_induce_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_induce_test.c -lm
"$BIN"
echo 'PASS sdr_induce（反合一归纳 / 覆盖正例 / 不过泛 / 谓词不同拒绝）'
