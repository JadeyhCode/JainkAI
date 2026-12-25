#!/bin/sh
# v0.16c（原 v0.17o） 真实引擎二进制集成测试：::gunify provenance 经 build_aip 端到端可用
# 防止"头文件改了但 build_aip 是旧的"这种假通过。
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
LOG=${TMPDIR:-/tmp}/v17prov_binary_test.log
BIN=${TMPDIR:-/tmp}/v17prov_build_aip

# 从当前源码编一份临时二进制（不依赖本地 build_aip 是否新鲜）
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" main.c -lm >/dev/null 2>&1
printf '::gunify proof prove Q(a) | P(a) ; ~P(?x) v Q(?x)\n::gunify provenance e0\n::gunify provenance nope\n::quit\n' \
  | "$BIN" --model model.bin > "$LOG" 2>&1

grep -q 'status=proved' "$LOG"
grep -q 'proof_run=0 clauses=5 encoded=1' "$LOG"
grep -q 'provenance=e0 visited=5 facts=3 status=ok' "$LOG"
grep -q 'provenance=nope status=missing' "$LOG"

echo 'PASS v17prov_binary（::gunify provenance 经真实 build_aip 端到端）'
