#!/bin/sh
# v0.16c（原 v0.17g） 语义补丁搜索自测：fixed（带假设标签）/ already_ok / 跨输入探针拒绝过拟合
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"

out=$(python3 tools/v17semdebug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --probe '10
:55')
printf '%s\n' "$out" | grep -q '"status": "fixed"'
printf '%s\n' "$out" | grep -q '"hypothesis": "H1_loop_bound"'

out=$(python3 tools/v17semdebug.py --src tests/v17/bug_square.c --input '21
' --want 42 --probe '7
:14')
printf '%s\n' "$out" | grep -q '"status": "fixed"'
printf '%s\n' "$out" | grep -q '"from": "\*"'

out=$(python3 tools/v17semdebug.py --src tests/v17/bug_double.c --input '21
' --want 441 --probe '7
:49')
printf '%s\n' "$out" | grep -q '"status": "fixed"'

out=$(python3 tools/v17semdebug.py --src tests/v17/bug_sum.c --input '5
' --want 15)
printf '%s\n' "$out" | grep -q '"status": "already_ok"'

if python3 tools/v17semdebug.py --src tests/v17/bug_sum_broken.c --input '5
' --want 15 --probe '10
:54' | grep -q '"status": "fixed"'; then
  echo "FAIL: single-input overfit accepted" >&2; exit 1
fi

echo "PASS v17semdebug（H1 边界 / H2 算子 / already_ok / 跨输入探针）"
