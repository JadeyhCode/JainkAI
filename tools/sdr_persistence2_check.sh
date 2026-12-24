#!/bin/sh
# v0.17pre 完整学习状态持久化与跨进程续学
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_persistence2
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/sdr_persistence2_test.c -lm
"$BIN"
echo 'PASS sdr_persistence2（窗口/假设/概念/动态经验持久化 + 续学 + 坏文件保护）'
