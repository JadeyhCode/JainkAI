#!/bin/sh
# tools/build_knowledge_model.sh — 把知识三元组灌进出厂模型（不覆盖 model.bin）
#
# 用法：sh tools/build_knowledge_model.sh <输出.bin> <三元组文件>...
#   每个三元组文件走 `::ingest`（主体<TAB>关系<TAB>客体；行尾 \ 续行；# 注释）
#   输入模型是 model.bin（出厂基线，只读）；输出另存，不改基线。
# 说明：这是"扩图"不是"训练"——边/节点由 ::ingest 直接写入同一张图，
#   不经过语料共现训练；所以它补的是知识，不改变语言/对话行为。
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
OUT=${1:?用法: sh tools/build_knowledge_model.sh <输出.bin> <三元组文件>...}
shift
[ -s model.bin ] || { echo 'FAIL: 缺 model.bin'; exit 1; }
[ -x build_aip ] || { echo 'FAIL: 先编译 build_aip'; exit 1; }
[ "$#" -ge 1 ] || { echo 'FAIL: 至少给一个三元组文件'; exit 1; }
WORK=$(mktemp "${TMPDIR:-/tmp}/aip_knowledge.XXXXXX")
cp model.bin "$WORK"
IN=$(mktemp "${TMPDIR:-/tmp}/aip_knowledge_in.XXXXXX")
: > "$IN"
for f in "$@"; do
    [ -s "$f" ] || { echo "FAIL: 三元组文件不存在或为空：$f"; rm -f "$WORK" "$IN"; exit 1; }
    printf '::ingest %s\n' "$f" >> "$IN"
done
printf '::save %s\n::stats\n::quit\n' "$OUT" >> "$IN"
/usr/bin/time -f '  灌图+存盘墙钟 %e s（峰值 RSS %M KB）' ./build_aip --model "$WORK" < "$IN" 2>&1 \
    | grep -aE '导入|符号节点|已保存|墙钟' || true
rm -f "$WORK" "$IN"
[ -s "$OUT" ] || { echo 'FAIL: 没有生成输出模型'; exit 1; }
echo "生成：$OUT"
