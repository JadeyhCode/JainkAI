#!/bin/sh
# scale_knowledge — 知识模型构建脚本自检：::ingest 真三元组后节点/边增加且可查回
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
[ -s model.bin ] || { echo 'FAIL: 缺 model.bin'; exit 1; }
[ -x build_aip ] || { echo 'FAIL: 先编译 build_aip'; exit 1; }
T=$(mktemp -d "${TMPDIR:-/tmp}/aip_scale_know.XXXXXX")
trap 'rm -rf "$T"' EXIT INT TERM
printf '函数:foo_scale\t原型\tint foo_scale(void);\n函数:foo_scale\t头\tfoo_scale.h\n类:FooScale\t定义于\t文件:foo_scale.c\n' > "$T/k.triples"
sh tools/build_knowledge_model.sh "$T/k.bin" "$T/k.triples" > "$T/build.log" 2>&1
[ -s "$T/k.bin" ] || { echo 'FAIL: 没生成模型'; cat "$T/build.log"; exit 1; }
grep -q '写进去 3 条' "$T/build.log" || { echo 'FAIL: ingest 条数不对'; cat "$T/build.log"; exit 1; }
OUT=$(printf '::rel 函数:foo_scale\n::rel 类:FooScale\n::quit\n' | ./build_aip --model "$T/k.bin" 2>/dev/null)
printf '%s' "$OUT" | grep -q 'foo_scale --\[原型\]--> int foo_scale(void);' || { echo 'FAIL: 查不回原型'; echo "$OUT" | head -5; exit 1; }
printf '%s' "$OUT" | grep -q 'foo_scale --\[头\]--> foo_scale.h' || { echo 'FAIL: 查不回头'; exit 1; }
printf '%s' "$OUT" | grep -q 'FooScale --\[定义于\]--> 文件:foo_scale.c' || { echo 'FAIL: 查不回定义于'; exit 1; }
BEFORE=$(printf '::stats\n::quit\n' | ./build_aip --model model.bin 2>/dev/null | grep -a '符号节点=' | head -1 | sed 's/.*符号节点=\([0-9]*\).*/\1/')
AFTER=$(printf '::stats\n::quit\n' | ./build_aip --model "$T/k.bin" 2>/dev/null | grep -a '符号节点=' | head -1 | sed 's/.*符号节点=\([0-9]*\).*/\1/')
[ "$AFTER" -gt "$BEFORE" ] || { echo "FAIL: 节点数没增加（$BEFORE → $AFTER）"; exit 1; }
echo "PASS scale_knowledge（::ingest 三元组可查回；节点 $BEFORE → $AFTER）"
