#!/bin/sh
# v0.17pre ::sdr 命令端到端（真实二进制）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" main.c -lm
out=$(printf '::sdr stats\n::sdr learn cat animal\n::sdr recall cat\n::sdr bind cat dog\n::sdr teach a b\n::sdr predict a\n::sdr concepts\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q '\[sdr\] dim=8192 active=163'
printf '%s\n' "$out" | grep -q 'learn=cat->animal updates=1'
printf '%s\n' "$out" | grep -q 'recall=cat active=64'
printf '%s\n' "$out" | grep -q 'bind=cat+dog active=163'
printf '%s\n' "$out" | grep -q 'teach=a->b updates=2 concepts=1'
printf '%s\n' "$out" | grep -q 'predict=a active=64'
echo 'PASS sdr_cmd（::sdr encode/bind/learn/recall/concepts/stats）'
# 跨进程保存/加载：第二个进程加载后仍能召回
out=$(printf '::sdr learn cat animal\n::sdr save /tmp/sdr_cmd_state.bin\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'save=/tmp/sdr_cmd_state.bin rows=163'
out=$(printf '::sdr load /tmp/sdr_cmd_state.bin\n::sdr recall cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'load=/tmp/sdr_cmd_state.bin rows=163'
printf '%s\n' "$out" | grep -q 'recall=cat active=64'
rm -f /tmp/sdr_cmd_state.bin
echo 'PASS sdr_cmd（跨进程 save/load 后召回）'
# 旧 active 接口也可使用新的 SDR 主体
out=$(printf '::glearn active sdrteach cat animal\n::glearn active sdrpredict cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sdrteach=cat->animal updates=1 concepts=1'
printf '%s\n' "$out" | grep -q 'sdrpredict=cat active=64'
echo 'PASS sdr_cmd（::glearn active sdrteach/sdrpredict）'
