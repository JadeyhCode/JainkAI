#!/usr/bin/env python3
"""v0.20 locked 失败归因：语言层（无候选）/关系层（有候选但错）/算术层（候选接近）。"""
import json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r, gsm8k_bag as bag
from gsm8k_select2 import pick, cands
test=sys.argv[1] if len(sys.argv)>1 else 'tests/data/gsm8k_holdout200.jsonl'
rows=c.train_rows('/tmp/gsm8k_train_full.jsonl'); rules=r.train_rules('/tmp/gsm8k_train_full.jsonl')
cnt={'pass':0,'language':0,'relation':0,'arithmetic':0}; n=0
for l in open(test):
 d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
 vals=cands(d['question'],rows,rules)
 try: chosen=pick(d['question'],rows,rules)
 except Exception: chosen=None
 if chosen is not None and abs(float(chosen)-gold)<1e-6: cnt['pass']+=1
 elif not vals: cnt['language']+=1
 elif any(abs(float(v)-gold)<=max(1,abs(gold)*0.1) for v in vals.values()): cnt['arithmetic']+=1
 else: cnt['relation']+=1
print(json.dumps({'n':n,**cnt},ensure_ascii=False))
