#!/bin/sh
# v0.16c（原 v0.17g''） 补丁上图端到端：生成的三元组能被 C 图引擎 ::ingest 吃进去（边数增加）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"

TMP=$(mktemp -d /tmp/v17ingest.XXXXXX)
trap 'rm -rf "$TMP"' EXIT INT TERM

# 冻结 worktree 里没有 build_aip：按需编译（C 代码未改，构建应过）
AIP=./build_aip
if [ ! -x "$AIP" ]; then
  AIP="$TMP/build_aip"
  gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$AIP" main.c -lm >/dev/null 2>&1
fi
cp model.bin "$TMP/model.bin"

python3 tools/v17semdebug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --probe '10
:55' > "$TMP/patch.json"
python3 tools/v17patch_graph.py --patch "$TMP/patch.json" --out "$TMP/patch.triples" >/dev/null
[ "$(wc -l < "$TMP/patch.triples" | tr -d ' ')" -eq 5 ]

printf '::ingest %s\n::quit\n' "$TMP/patch.triples" \
  | "$AIP" --model "$TMP/model.bin" > "$TMP/out.log" 2>&1

# 只取 [统计] 行的边数（避免误匹配「已删边=0」）
before=$(grep '^\[统计\]' "$TMP/out.log" | head -1 | sed -n 's/.*边=\([0-9]*\).*/\1/p')
after=$(grep '^\[统计\]' "$TMP/out.log" | tail -1 | sed -n 's/.*边=\([0-9]*\).*/\1/p')
[ -n "$before" ] && [ -n "$after" ]
delta=$((after - before))
[ "$delta" -eq 5 ] || { echo "FAIL: 边数增量 $delta != 5"; tail -5 "$TMP/out.log"; exit 1; }
grep -q '写进去 5 条；重复 0；坏行 0' "$TMP/out.log"

echo "PASS v17ingest（补丁三元组 ::ingest 成功，边 +$delta）"
