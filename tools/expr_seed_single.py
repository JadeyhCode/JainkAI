#!/usr/bin/env python3
"""v0.16a 单种子模型 locked 分数（float64，train+dev），测种子方差。"""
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
ap=argparse.ArgumentParser(); ap.add_argument('--seed',type=int,required=True); a=ap.parse_args()
X=[];Y=[]
for q,g in load('/mnt/models/v16a/train_dev_full.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 for v,e in allv.items():
  if abs(v)>1e9: continue
  X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
X=np.array(X); Y=np.array(Y)
c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed)
c.fit(X,Y)
ok=0;n=0
for q,g in load('tests/data/gsm8k_holdout200.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 if not allv: continue
 cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
 F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
 p=c.predict_proba(F)[:,1]
 ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
print(json.dumps({'seed':a.seed,'single':ok,'n':n}))
