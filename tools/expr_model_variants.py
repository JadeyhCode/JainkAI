#!/usr/bin/env python3
"""v0.16a 非神经模型族对比（train+dev 训练，locked 只验收，seeds 1,2,3 平均）：
HistGB(不同正则)、GradientBoosting、RandomForest、LogisticRegression。"""
import json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier, GradientBoostingClassifier, RandomForestClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.preprocessing import StandardScaler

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
X=np.array(X); Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),flush=True)
cache=[]
for q,g in load('tests/data/gsm8k_holdout200.jsonl'):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 if not allv: continue
 cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
 cache.append((q,g,cs,np.array([f2.feats2(q,v,e,ns) for v,e in cs])))

def evaluate(clfs):
 ok=0;n=0
 for q,g,cs,F in cache:
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
 return ok,n

def mk(name):
 if name=='hgb_l2': return HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1,l2_regularization=1.0)
 if name=='hgb_leaf': return HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_leaf_nodes=31,min_samples_leaf=50,random_state=1)
 if name=='hgb_leaf2': return HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_leaf_nodes=63,min_samples_leaf=20,random_state=1)
 if name=='gb': return GradientBoostingClassifier(n_estimators=150,learning_rate=0.08,max_depth=4,random_state=1)
 if name=='rf': return RandomForestClassifier(n_estimators=200,max_depth=16,min_samples_leaf=5,n_jobs=4,random_state=1)
 if name=='lr': return LogisticRegression(max_iter=1000,C=1.0)
for name in ['hgb_l2','hgb_leaf','hgb_leaf2','gb','rf','lr']:
 try:
  if name=='lr':
   sc=StandardScaler().fit(X)
   c=mk(name).fit(sc.transform(X),Y)
   ok=0;n=0
   for q,g,cs,F in cache:
    p=c.predict_proba(sc.transform(F))[:,1]
    ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
   print(json.dumps({'model':'lr','single':ok,'n':n}),flush=True)
  else:
   clfs=[mk(name) for _ in range(3)]
   # 3 seeds: rebuild with seeds 1,2,3
   for i,c in enumerate(clfs):
    c.set_params(random_state=1+i)
    c.fit(X,Y)
   ok,n=evaluate(clfs)
   print(json.dumps({'model':name,'single':ok,'n':n}),flush=True)
 except Exception as e:
  print(name,'ERR',type(e).__name__,e,flush=True)
