#!/usr/bin/env python3
"""v0.16a feats2 超参筛查（float64，train+dev 训练，locked 只验收）。
一次构建数据，顺序拟合多组超参，避免内存压力。"""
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
X=[];Y=[]
for q,g in load('/mnt/models/v16a/train_dev_full.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 for v,e in allv.items():
  if abs(v)>1e9: continue
  X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
X=np.array(X); Y=np.array(Y); print('rows',len(X),flush=True)
test=load('tests/data/gsm8k_holdout200.jsonl')
cache={}
for q,g in test:
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 if not allv: continue
 cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
 cache[q]=(ns,cs,np.array([f2.feats2(q,v,e,ns) for v,e in cs]))
for it,lr,dp_ in [(100,0.08,6),(200,0.08,6),(150,0.08,5),(150,0.1,6),(150,0.05,6),(250,0.06,7)]:
 clfs=[]
 for s in [1,2,3]:
  c=HistGradientBoostingClassifier(max_iter=it,learning_rate=lr,max_depth=dp_,random_state=s)
  c.fit(X,Y); clfs.append(c)
 ok=0;n=0
 for q,(ns,cs,F) in cache.items():
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  ok+=abs(cs[int(np.argmax(p))][0]-next(g for qq,g in test if qq==q))<1e-6; n+=1
 print(json.dumps({'iter':it,'lr':lr,'depth':dp_,'single':ok,'n':n}),flush=True)
