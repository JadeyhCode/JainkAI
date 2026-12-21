#!/bin/sh
# v0.16c（原 v0.17g'） 补丁上图自测：图事实 + rw.h 风格重写 + RW_UNBOUND 形状检查
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"

# H1 循环边界补丁 → 图事实与重写
python3 tools/v17semdebug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --probe '10
:55' > /tmp/v17pg_h1.json
out=$(python3 tools/v17patch_graph.py --patch /tmp/v17pg_h1.json 2>&1)
printf '%s\n' "$out" | grep -q '"hypothesis": "H1_loop_bound"'
printf '%s\n' "$out" | grep -q '"rewrite": "?x < ?y => ?x <= ?y cost=1"'
printf '%s\n' "$out" | grep -q '"rw_shape_ok": true'

# H2 算子补丁 → op 重写
python3 tools/v17semdebug.py --src tests/v17/bug_double.c --input '21
' --want 441 --probe '7
:49' > /tmp/v17pg_h2.json
out=$(python3 tools/v17patch_graph.py --patch /tmp/v17pg_h2.json 2>&1)
printf '%s\n' "$out" | grep -q '"hypothesis": "H2_arith_arith_output"'
printf '%s\n' "$out" | grep -q 'op + => op \* cost=2'

# 三元组输出（TAB 分隔，:ingest 可吃）
python3 tools/v17patch_graph.py --patch /tmp/v17pg_h1.json --out /tmp/v17pg.triples >/dev/null
grep -q '补丁:p95_H1_loop_bound	假设	H1_loop_bound' /tmp/v17pg.triples
grep -q '补丁:p95_H1_loop_bound	改写	< -> <=' /tmp/v17pg.triples

# not_fixed 不产生图事实
python3 tools/v17semdebug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --probe '10
:54' > /tmp/v17pg_nf.json 2>/dev/null || true
out=$(python3 tools/v17patch_graph.py --patch /tmp/v17pg_nf.json 2>&1)
printf '%s\n' "$out" | grep -q '"status": "skip"'

echo "PASS v17patch_graph（H1/H2 重写 + 三元组 + skip）"
