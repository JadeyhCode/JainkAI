#!/usr/bin/env python3
"""检查 float32 训练是否改变 feats2 集成结果（可复现性验证）。"""
import json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
rows=load('/mnt/models/v16a/train_dev_full.jsonl')
X=[];Y=[]
for q,g in rows:
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 for v,e in allv.items():
  if abs(v)>1e9: continue
  X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
X64=np.array(X); Y=np.array(Y); X32=X64.astype(np.float32)
for name,Xa in [('float64',X64),('float32',X32)]:
 clfs=[]
 for s in [1,2,3]:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(Xa,Y); clfs.append(c)
 ok=0;n=0
 for q,g in load('tests/data/gsm8k_holdout200.jsonl'):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs]).astype(Xa.dtype)
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
 print(name,ok,n,flush=True)
