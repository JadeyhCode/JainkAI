#!/bin/sh
# v0.16c（原 v0.17j） 真实补丁→rw 执行闭环自测（semdebug 输出 → rw 规格 → C 引擎执行）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17rw_real_test
LOG=${TMPDIR:-/tmp}/v17rw_real_test.log
SPEC=${TMPDIR:-/tmp}/v17rw_real_spec.tsv
: > "$SPEC"

gen(){ # $1=fixture $2=input $3=want $4=probe
  python3 tools/v17semdebug.py --src "tests/v17/$1.c" --input "$2" --want "$3" --probe "$4" > "$TMP_P" 2>/dev/null
  python3 tools/v17patch_to_rw.py --patch "$TMP_P" --src "tests/v17/$1.c" --out "$TMP_S" >/dev/null 2>&1
  cat "$TMP_S" >> "$SPEC"
}
TMP_P=${TMPDIR:-/tmp}/v17rw_real_patch.json
TMP_S=${TMPDIR:-/tmp}/v17rw_real_one.tsv

gen bug_sum_broken '5
' 15 '10
:55'
gen bug_double '21
' 441 '7
:49'
gen bug_square '21
' 42 '7
:14'
[ "$(wc -l < "$SPEC" | tr -d ' ')" -eq 3 ]

gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" tools/v17rw_real.c -lm
"$BIN" "$SPEC" > "$LOG" 2>&1
rc=$?
tail -4 "$LOG"
[ "$rc" -eq 0 ]
grep -q '3 过 / 0 红' "$LOG"

echo 'PASS v17rwreal（3 条真实补丁经 rw_apply 执行 3/3）'
