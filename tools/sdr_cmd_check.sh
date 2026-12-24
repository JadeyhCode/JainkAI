#!/bin/sh
# v0.17pre ::sdr 命令端到端（真实二进制）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" main.c -lm
out=$(printf '::sdr stats\n::sdr learn cat animal\n::sdr recall cat\n::sdr bind cat dog\n::sdr concepts\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q '\[sdr\] dim=8192 active=163'
printf '%s\n' "$out" | grep -q 'learn=cat->animal updates=1'
printf '%s\n' "$out" | grep -q 'recall=cat active=64'
printf '%s\n' "$out" | grep -q 'bind=cat+dog active=163'
echo 'PASS sdr_cmd（::sdr encode/bind/learn/recall/concepts/stats）'
