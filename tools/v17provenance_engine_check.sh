#!/bin/sh
# v0.16c（原 v0.17n） 引擎内 provenance 子命令自测（C 级）：::gunify provenance <id>
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/v17prov_int_test
LOG=${TMPDIR:-/tmp}/v17prov_int_test.log
SRC=tools/_v17prov_int.c
trap 'rm -f "$SRC"' EXIT INT TERM
cat > "$SRC" <<'EOF'
#include "../agent.h"
#include <stdio.h>
static int fail=0;
static void chk(int c,const char*s){ if(!c){printf("FAIL %s\n",s);fail++;} }
int main(void){
  ug_cmd("clear");
  ug_cmd("proof prove Q(a) | P(a) ; ~P(?x) v Q(?x)");
  ug_cmd("provenance e0");
  chk(g_ugn==9,"proof graph nodes");
  chk(g_ugen>=18,"proof graph edges");
  ug_cmd("provenance nope");
  ug_cmd("audit");
  return fail?1:0;
}
EOF
gcc -std=c11 -O2 -Wall -Wextra -Werror -o "$BIN" "$SRC" -lm
"$BIN" > "$LOG" 2>&1
rc=$?
tail -4 "$LOG"
[ "$rc" -eq 0 ]
grep -q 'provenance=e0 visited=5 facts=3 status=ok' "$LOG"
grep -q 'provenance=nope status=missing' "$LOG"
echo 'PASS v17provenance_engine（引擎内 provenance：结论→3 事实、missing 边界）'
