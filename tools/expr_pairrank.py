#!/usr/bin/env python3
"""v0.16a DP 候选 pairwise 线性排序器：正候选(值=gold)分数高于负候选。
训练只用 train(+dev)；val1473 选特征/正则；locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er, expr_feats2 as f2

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def fvec(q,v,e,ns,mode):
 return er.feats(q,v,e,ns) if mode=='base' else f2.feats2(q,v,e,ns)

def groups(rows,max_n,mode,neg_cap=15,seed=1):
 rng=np.random.RandomState(seed); out=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  pos=[fvec(q,v,e,ns,mode) for v,e in cs if abs(v-g)<1e-6]
  neg=[fvec(q,v,e,ns,mode) for v,e in cs if abs(v-g)>=1e-6]
  if pos and neg: out.append((pos,neg))
 return out

def build_pairs(G,neg_cap,seed=1):
 """pairwise：pos-neg 差为正；同时反转成负样本，保证两类都在。"""
 rng=np.random.RandomState(seed); X=[];Y=[]
 for pos,neg in G:
  idx=rng.choice(len(neg),size=min(neg_cap,len(neg)),replace=False)
  for p in pos:
   for j in idx:
    d=[a-b for a,b in zip(p,neg[j])]
    X.append(d); Y.append(1)
    X.append([-x for x in d]); Y.append(0)
 return np.array(X),np.array(Y)

def fit(X,Y,C=1.0):
 from sklearn.linear_model import LogisticRegression
 from sklearn.preprocessing import StandardScaler
 sc=StandardScaler().fit(X)
 m=LogisticRegression(C=C,max_iter=1000).fit(sc.transform(X),Y)
 return m,sc

def evaluate(model,rows,max_n,mode):
 m,sc=model; ok=0;n=0;orc=0
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([fvec(q,v,e,ns,mode) for v,e in cs])
  p=sc.transform(F)@m.coef_[0]
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--mode',default='f2')
 ap.add_argument('--neg-cap',type=int,default=15)
 ap.add_argument('--C',type=float,default=1.0)
 a=ap.parse_args()
 G=groups(load(a.train),a.max_n,a.mode,a.neg_cap)
 X,Y=build_pairs(G,a.neg_cap)
 print('pairs',len(X),'dims',X.shape[1],file=sys.stderr)
 model=fit(X,Y,a.C)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(model,load(path),a.max_n,a.mode)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc,'mode':a.mode}))
if __name__=='__main__': main()
