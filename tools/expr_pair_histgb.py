#!/usr/bin/env python3
"""v0.16a pairwise HistGB 排序：
训练：每题取 gold 候选 × 采样 neg 个负候选，构造差值特征 d=x_pos-x_neg，
标签 1；反向 d=x_neg-x_pos 标签 0。
推理：候选 c 的分数 = 平均_j P(c 胜 j)，j 取池中采样对手。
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

def build(rows,max_n,neg_cap,seed=1):
 rng=np.random.RandomState(seed); X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  if not pos: continue
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  neg=[i for i in range(len(cs)) if i not in pos]
  if len(neg)>neg_cap: neg=list(rng.choice(neg,size=neg_cap,replace=False))
  for pi in pos:
   for ni in neg:
    d=F[pi]-F[ni]
    X.append(d); Y.append(1)
    X.append(-d); Y.append(0)
 return np.array(X),np.array(Y)

def score_cands(clf,F,rng,opp=24):
 m=len(F)
 idx=np.arange(m)
 if m>opp: idx=rng.choice(m,size=opp,replace=False)
 D=(F[:,None,:]-F[idx][None,:,:]).reshape(-1,F.shape[1])
 p=clf.predict_proba(D)[:,1].reshape(m,len(idx))
 return p.mean(1)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--neg-cap',type=int,default=20)
 a=ap.parse_args()
 X,Y=build(load(a.train),a.max_n,a.neg_cap)
 print('pairs',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=6,random_state=1)
 clf.fit(X,Y)
 rng=np.random.RandomState(0)
 ok=0;n=0;orc=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v,e in cs)
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  s=score_cands(clf,F,rng)
  ok+=abs(cs[int(np.argmax(s))][0]-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
