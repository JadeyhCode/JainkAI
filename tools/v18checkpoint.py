#!/usr/bin/env python3
"""从 v18learn_pairs 日志提取 checkpoint：1M/10M/50M/100M/250M。"""
import json, sys
marks=[1000000,10000000,50000000,100000000,250000000]
out={}; last=None
for line in open(sys.argv[1], encoding="utf-8", errors="ignore"):
    line=line.strip()
    if not line.startswith("{"): continue
    try: d=json.loads(line)
    except Exception: continue
    if "edges" not in d: continue
    last=d
    for m in marks:
        if d["edges"]>=m and m not in out: out[m]=d
out["last"]=last
print(json.dumps(out, ensure_ascii=False))
