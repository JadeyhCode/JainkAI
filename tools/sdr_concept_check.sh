#!/bin/sh
# v0.17pre 概念层验证：SDR 模式压缩成概念、去重、衰减
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_concept_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_concept_test.c -lm
"$BIN"
echo 'PASS sdr_concept（合并/新建/组合/衰减/概念参与联想）'
