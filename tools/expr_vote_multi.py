#!/usr/bin/env python3
"""v0.16a 多池多数投票：对同一题用 DP(4)、DP(5)、perm(4)、aug(4) 四个池各自训练一个 feats2 模型，
推理时每个池取 top1 值，按值投票（票数最高者胜，平票取概率和最大）。"""
import argparse,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_perm_ens as pe, expr_aug_ens as aug
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def pools():
 def dp4(q):
  ns=dp.numbers(q); return ns,dp.enum(ns,4)
 def dp5(q):
  ns=dp.numbers(q); return ns,dp.enum(ns,5)
 def perm4(q):
  ns=dp.numbers(q); return ns,pe.enum_perm(ns,4)
 def aug4(q):
  ns=dp.numbers(q); ex=aug.implicit_consts(q); a=dp.enum(ns+ex,min(4,len(ns)+len(ex))) if ns+ex else {}
  return ns,a
 return {'dp4':dp4,'dp5':dp5,'perm4':perm4,'aug4':aug4}

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 P=pools(); models={}
 for name,fn in P.items():
  X=[];Y=[]
  for q,g in load(a.train):
   ns,allv=fn(q)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
  X=np.array(X); Y=np.array(Y); print(name,'rows',len(X),flush=True)
  clfs=[]
  for s in seeds:
   c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
   c.fit(X,Y); clfs.append(c)
  models[name]=clfs
 ok=0;n=0
 for q,g in load(a.test):
  votes=collections.Counter(); probsum=collections.defaultdict(float)
  for name,fn in P.items():
   ns,allv=fn(q)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   if not cs: continue
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in models[name]],axis=0)
   i=int(np.argmax(p)); votes[round(cs[i][0],6)]+=1; probsum[round(cs[i][0],6)]+=float(p[i])
  if not votes: continue
  best=max(votes,key=lambda v:(votes[v],probsum[v]))
  ok+=abs(best-g)<1e-9; n+=1
 print(json.dumps({'n':n,'single':ok}))
if __name__=='__main__': main()
