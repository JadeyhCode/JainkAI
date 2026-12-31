#!/bin/sh
# c7b2_to_triples.sh — 把 .c7b2.gz 分片**流式**导出成干净三元组（跨分片去重）
#
# 用法：sh tools/c7b2_to_triples.sh <输出.triples> <每源最多分片数|0|all> <源目录...> [选项]
#   MAX=0 / MAX=all / ALL=1  全量导出（不限分片数）
#   SKIP=<k>                 跳过每个源的前 k 个分片（默认 0；分批导出用）
#   TMP=<目录>               外部排序临时目录（默认 /mnt/models/tlndb-knowledge/tmp）
#   SORTBUF=<大小>           sort 主存缓冲（默认 2G）
#   选项：
#     --clean            中文关系 + 非空 + 合法 UTF-8 + 无 TAB/CR/LF（默认）
#     --keep-code        保留 `代码` 关系（多行函数体；隐含 --clean）
#     --allow-ascii-rel  允许合法非中文关系：`命名空间:本地名`（如 wd:P31）
#     --ascii-rel-file F 追加允许的非中文关系名（一行一个，`#` 注释）
#     --full             = --clean --keep-code --allow-ascii-rel
#   · 不再写无界 raw 临时文件：每个分片直接灌进 FIFO，由后台
#     `LC_ALL=C sort -u`（或 `sort -z -u`）流式去重后写 OUT；
#   · 含 `代码` 时输出 NUL 分隔的**逻辑记录**（多行函数体不会被 sort 打散），
#     消费时用 `::ingest --records <文件>`。默认 --clean 输出仍是老的逐行格式，
#     兼容旧 ::ingest；
#   · 只读分片，不写源目录。
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?用法: sh tools/c7b2_to_triples.sh <输出.triples> <每源最多分片数|0|all> <源目录...> [选项]}
MAX=${2:?}; shift 2
[ "$#" -ge 1 ] || { echo 'FAIL: 至少给一个源目录'; exit 1; }

ALLMODE=0
case "$MAX" in
    0|all|ALL) ALLMODE=1 ;;
esac
[ "${ALL:-0}" = 1 ] && ALLMODE=1
SKIP=${SKIP:-0}
SORTBUF=${SORTBUF:-2G}
TMPBASE=${TMP:-/mnt/models/tlndb-knowledge/tmp}
mkdir -p "$TMPBASE"
WORK=$(mktemp -d "$TMPBASE/c7b2t.XXXXXX")
trap 'rm -rf "$WORK"' EXIT INT TERM
DUMP="$WORK/c7b2dump"
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$DUMP" "$ROOT/tools/c7b2dump.c"

DUMPFLAGS="--clean"
REC=0
SRCS=""
want_file=0
for a in "$@"; do
    if [ "$want_file" = 1 ]; then
        DUMPFLAGS="$DUMPFLAGS --ascii-rel-file $a"
        want_file=0
        continue
    fi
    case "$a" in
    --clean) DUMPFLAGS="--clean" ;;
    --keep-code) DUMPFLAGS="$DUMPFLAGS --keep-code"; REC=1 ;;
    --allow-ascii-rel) DUMPFLAGS="$DUMPFLAGS --allow-ascii-rel" ;;
    --ascii-rel-file) want_file=1 ;;
    --full) DUMPFLAGS="--full"; REC=1 ;;
    --records) REC=1 ;;
    -*) echo "FAIL: 未知选项 $a" >&2; exit 1 ;;
    *) SRCS="$SRCS $a" ;;
    esac
done
[ "$want_file" = 0 ] || { echo 'FAIL: --ascii-rel-file 后面要跟文件' >&2; exit 1; }

FIFO="$WORK/fifo"
mkfifo "$FIFO"
if [ "$REC" = 1 ]; then
    ( LC_ALL=C sort -z -u -T "$WORK" -S "$SORTBUF" < "$FIFO" \
        | awk 'BEGIN{RS="\0"; ORS="\0"} {n++; print $0} END{print n+0 > "'"$WORK"'/uniq.count"}' > "$OUT" ) &
else
    ( LC_ALL=C sort -u -T "$WORK" -S "$SORTBUF" < "$FIFO" > "$OUT" ) &
fi
SPID=$!
exec 3>"$FIFO"
n=0
for d in $SRCS; do
    if [ -d "$d/shards" ]; then SD="$d/shards"
    elif [ -d "$d" ]; then SD="$d"
    else SD="/mnt/models/$d/shards"
    fi
    per=0
    for f in "$SD"/*.c7b2.gz; do
        [ -f "$f" ] || continue
        per=$((per + 1))
        [ "$per" -le "$SKIP" ] && continue
        if [ "$ALLMODE" = 0 ] && [ "$n" -ge "$MAX" ]; then break; fi
        zcat "$f" > "$WORK/s.c7b2"
        "$DUMP" "$WORK/s.c7b2" 100000000 $DUMPFLAGS 2>>"$WORK/dump.log" > "$FIFO"
        n=$((n + 1))
    done
done
exec 3>&-
wait "$SPID"
raw=$(awk '/^导出 /{s+=$2} END{print s+0}' "$WORK/dump.log" 2>/dev/null || echo 0)
if [ "$REC" = 1 ]; then uniq=$(cat "$WORK/uniq.count" 2>/dev/null || echo 0)
else uniq=$(wc -l < "$OUT" | tr -d ' '); fi
printf 'shards=%s raw=%s unique=%s -> %s\n' "$n" "$raw" "$uniq" "$OUT"
