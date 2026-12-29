#!/bin/sh
# tools/scale_model_bench.sh — 量一个模型文件：节点/边、载入耗时、峰值 RSS、一条查询
# 用法：sh tools/scale_model_bench.sh <模型.bin> [查询文本]
# 只读，不改模型；输出一行 "nodes=... edges=... load_s=... rss_kb=... query=..."
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
M=${1:?用法: sh tools/scale_model_bench.sh <模型.bin> [查询文本]}
Q=${2:-"猫 属于 动物 吗"}
[ -s "$M" ] || { echo "FAIL: 模型不存在：$M"; exit 1; }
[ -x build_aip ] || { echo "FAIL: 先编译 build_aip"; exit 1; }
STAT=$(printf '::stats\n::quit\n' | ./build_aip --model "$M" 2>/dev/null | grep -a '符号节点=' | head -1)
NODES=$(printf '%s' "$STAT" | sed 's/.*符号节点=\([0-9]*\).*/\1/')
EDGES=$(printf '%s' "$STAT" | sed 's/.*边=\([0-9]*\).*/\1/')
TMP=$(mktemp "${TMPDIR:-/tmp}/aip_bench.XXXXXX")
if command -v /usr/bin/time >/dev/null 2>&1; then
    printf '::quit\n' | /usr/bin/time -f '%e %M' -o "$TMP.t" ./build_aip --model "$M" >/dev/null 2>&1 || true
    read -r LOAD RSS < "$TMP.t" 2>/dev/null || { LOAD=0; RSS=0; }
else
    LOAD=0; RSS=0
fi
ANS=$(printf '%s\n::quit\n' "$Q" | timeout 120 ./build_aip --model "$M" 2>/dev/null | grep -a 'AI >' | head -1 | sed 's/^.*AI > //')
rm -f "$TMP" "$TMP.t"
printf 'model=%s nodes=%s edges=%s load_s=%s rss_kb=%s\nquery=%s\nanswer=%s\n' \
    "$M" "${NODES:-0}" "${EDGES:-0}" "${LOAD:-0}" "${RSS:-0}" "$Q" "$ANS"
