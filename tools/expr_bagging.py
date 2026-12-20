#!/usr/bin/env python3
"""v0.16a 题目 bootstrap 集成 + 负样本子采样：
每轮随机抽 80% 训练题、每题最多 neg_cap 个负样本，训练 1 个 HistGB；
多轮概率平均。目标是降低种子方差、提升 locked 单解。
train+dev 训练，locked 只验收。"""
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

def build_rows(rows,max_n,neg_cap,rng):
 X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  neg=[i for i in range(len(cs)) if i not in pos]
  if len(neg)>neg_cap: neg=list(rng.choice(neg,size=neg_cap,replace=False))
  for i in pos+neg:
   X.append(f2.feats2(q,cs[i][0],cs[i][1],ns)); Y.append(1 if i in pos else 0)
 return X,Y

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--rounds',type=int,default=8)
 ap.add_argument('--neg-cap',type=int,default=20)
 ap.add_argument('--frac',type=float,default=0.8)
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 rows=load(a.train)
 rng=np.random.RandomState(a.seed)
 clfs=[]
 for r in range(a.rounds):
  idx=rng.choice(len(rows),size=int(len(rows)*a.frac),replace=False)
  sub=[rows[i] for i in idx]
  X,Y=build_rows(sub,a.max_n,a.neg_cap,rng)
  X=np.array(X); Y=np.array(Y)
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed+r)
  c.fit(X,Y); clfs.append(c)
  print('round',r,'rows',len(X),'pos',Y.sum(),flush=True)
 ok=0;n=0;orc=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':orc,'rounds':a.rounds,'neg_cap':a.neg_cap}))
if __name__=='__main__': main()
