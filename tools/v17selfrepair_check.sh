#!/bin/sh
# v0.16c（原 v0.17k） 自修复闭环自测：变异→检测→语义补丁→跨输入验证，诚实报告修复/拒绝
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
REPORT=${TMPDIR:-/tmp}/v17selfrepair_report.json
python3 tools/v17selfrepair.py --out "$REPORT" >/dev/null
python3 - "$REPORT" <<'PY'
import json,sys
d=json.load(open(sys.argv[1],encoding='utf-8'))
assert d['mutations']==3, d
assert d['repaired']==1, d
assert d['refused']==2, d
h1=[x for x in d['details'] if x['status']=='repaired']
assert h1 and h1[0]['hypothesis']=='H1_loop_bound' and h1[0]['tried']==1, d
print('self-repair: 1 repaired (H1, 1 try), 2 refused (honest)')
PY
echo 'PASS v17selfrepair（变异3，修复1/拒绝2；不硬修不可达变异）'
