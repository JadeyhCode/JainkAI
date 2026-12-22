#!/bin/sh
# v0.16c（原 v0.17k） 自修复闭环自测：变异→检测→语义补丁→跨输入验证，诚实报告修复/拒绝
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
REPORT=${TMPDIR:-/tmp}/v17selfrepair_report.json
python3 tools/v17selfrepair.py --out "$REPORT" >/dev/null
python3 - "$REPORT" <<'PY'
import json,sys
d=json.load(open(sys.argv[1],encoding='utf-8'))
assert d['mutations']==4, d
assert d['repaired']==3, d
assert d['refused']==1, d
h1=[x for x in d['details'] if x['status']=='repaired']
assert len(h1)==3 and all(x['hypothesis']=='H1_loop_bound' for x in h1), d
assert h1[0]['tried']==1, d
ref=[x for x in d['details'] if x['status']=='refused']
assert ref and ref[0]['from']=='0' and ref[0]['to']=='1', d
print('self-repair: 3 repaired (H1), 1 refused (honest, s=0->1 out of hypothesis space)')
PY
echo 'PASS v17selfrepair（变异4，修复3/拒绝1；不硬修不可达变异）'
