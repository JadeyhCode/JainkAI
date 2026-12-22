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

# H1 泛化：比较站点不限于循环内（三元表达式 a<b 也可修），且含同向翻转
GEN=${TMPDIR:-/tmp}/v17sem_gen.c
if [ -f tests/v17/gen/max3.c ]; then
  sed 's/a>b/a<b/' tests/v17/gen/max3.c > "$GEN"
else
  printf '#include <stdio.h>\nint main(void){long a,b,c;if(scanf("%%ld %%ld %%ld",&a,&b,&c)!=3)return 2;long m=a<b?a:b;if(c>m)m=c;printf("%%ld\\n",m);return 0;}\n' > "$GEN"
fi
out=$(python3 tools/v17semdebug.py --src "$GEN" --input '3 9 4
' --want 9 --probe '9 3 4
:9')
printf '%s\n' "$out" | grep -q '"status": "fixed"'
printf '%s\n' "$out" | grep -q '"hypothesis": "H1_loop_bound"'
rm -f "$GEN"

# H2 不得把 printf 的格式符 % 当算术算子（v0.16c 修的 bug）
FMT=${TMPDIR:-/tmp}/v17sem_fmt.c
if [ -f tests/v17/gen/double_n.c ]; then
  sed 's/n\*2/n+2/' tests/v17/gen/double_n.c > "$FMT"
else
  printf '#include <stdio.h>\nint main(void){long n;if(scanf("%%ld",&n)!=1)return 2;printf("%%ld\\n",n+2);return 0;}\n' > "$FMT"
fi
out=$(python3 tools/v17semdebug.py --src "$FMT" --input '21
' --want 42 --probe '7
:14')
printf '%s\n' "$out" | grep -q '"status": "fixed"'
printf '%s\n' "$out" | grep -q '"from": "+"'
printf '%s\n' "$out" | grep -q '"to": "\*"'
rm -f "$FMT"

echo "PASS v17semdebug（H1 边界 / H1 全比较站点 / H2 算子（不碰格式符）/ already_ok / 跨输入探针）"
