#!/bin/sh
# c7b2_to_triples.sh — 把 .c7b2.gz 分片导出成干净三元组（去重）
#
# 用法：sh tools/c7b2_to_triples.sh <输出.triples> <每源最多分片数> <源目录...>
#   SKIP=<k>  跳过每个源的前 k 个分片（默认 0；分批导出用）
#   · 用 c7b2dump --clean 过滤非中文关系/代码片段/多行；
#   · 跨分片用 LC_ALL=C sort -u 去重（同一事实在多片重复只留一条）；
#   · 只读 /mnt/models/<源>/shards/*.c7b2.gz，不写源目录。
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?用法: sh tools/c7b2_to_triples.sh <输出.triples> <每源最多分片数> <源目录...>}
MAX=${2:?}; shift 2
[ "$#" -ge 1 ] || { echo 'FAIL: 至少给一个源目录'; exit 1; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/c7b2t.XXXXXX")
trap 'rm -rf "$TMP"' EXIT INT TERM
DUMP="$TMP/c7b2dump"
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$DUMP" "$ROOT/tools/c7b2dump.c"
: > "$TMP/raw"
SKIP=${SKIP:-0}
n=0
for d in "$@"; do
    per=0
    for f in /mnt/models/$d/shards/*.c7b2.gz; do
        [ -f "$f" ] || continue
        per=$((per + 1))
        [ "$per" -le "$SKIP" ] && continue
        [ "$n" -ge "$MAX" ] && break
        zcat "$f" > "$TMP/s.c7b2"
        "$DUMP" "$TMP/s.c7b2" 100000000 --clean 2>>"$TMP/dump.log" >> "$TMP/raw" || true
        n=$((n + 1))
    done
    [ "$n" -ge "$MAX" ] && break
done
LC_ALL=C sort -u "$TMP/raw" > "$OUT"
raw=$(wc -l < "$TMP/raw" | tr -d ' ')
uniq=$(wc -l < "$OUT" | tr -d ' ')
printf 'shards=%s raw=%s unique=%s -> %s\n' "$n" "$raw" "$uniq" "$OUT"
