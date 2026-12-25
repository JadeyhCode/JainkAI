#!/usr/bin/env python3
"""检查 float32 训练是否改变结果：一次只跑一种 dtype，避免同时占内存。"""
import argparse,json,re,sys,numpy as np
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
ap=argparse.ArgumentParser(); ap.add_argument('--dtype',default='float64'); ap.add_argument('--seeds',default='1,2,3'); a=ap.parse_args()
seeds=[int(x) for x in a.seeds.split(',')]
X=[];Y=[]
for q,g in load('/mnt/models/v16a/train_dev_full.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 for v,e in allv.items():
  if abs(v)>1e9: continue
  X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
X=np.array(X); Y=np.array(Y)
if a.dtype=='float32': X=X.astype(np.float32)
clfs=[]
for s in seeds:
 c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
 c.fit(X,Y); clfs.append(c)
ok=0;n=0
for q,g in load('tests/data/gsm8k_holdout200.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 if not allv: continue
 cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
 F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
 if a.dtype=='float32': F=F.astype(np.float32)
 p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
 ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
print(a.dtype,ok,n)
