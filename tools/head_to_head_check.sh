#!/bin/sh
# v0.17pre 与 learn.h 在同一既有任务集、相同预算下的直接对照
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/head_to_head_test
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/head_to_head_test.c -lm
"$BIN"
