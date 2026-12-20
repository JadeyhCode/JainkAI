#!/usr/bin/env python3
"""v0.16a 题干数字一步扩展池：对 DP(max_n=4) 的每个候选值 v，再用题干每个数字 n
做一步 + - * /（相当于“用上另一个题干数字”），池子 oracle 76→133。
训练时每题保留 gold + 随机 neg_cap 个负样本；推理用全池。train+dev 训练，locked 只验收。"""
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

def ext_pool(q,max_n=4):
 ns=dp.numbers(q); a=dp.enum(ns,max_n)
 out=dict(a)
 for v,e in list(a.items()):
  for n in ns:
   for o,val in (('+',v+n),('-',v-n),('*',v*n),('/',v/n if n else None)):
    if val is None or abs(val)>1e9: continue
    out.setdefault(round(val,6), f'({e} {o} {n})')
 return ns,out

def build(rows,max_n,neg_cap,seed=1):
 rng=np.random.RandomState(seed); X=[];Y=[]
 for q,g in rows:
  ns,vals=ext_pool(q,max_n)
  cs=[(v,e) for v,e in vals.items() if abs(v)<1e9]
  if not cs: continue
  pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  neg=[i for i in range(len(cs)) if i not in pos]
  if len(neg)>neg_cap: neg=list(rng.choice(neg,size=neg_cap,replace=False))
  for i in pos+neg:
   X.append(f2.feats2(q,cs[i][0],cs[i][1],ns)); Y.append(1 if i in pos else 0)
 return np.array(X,dtype=np.float32),np.array(Y)

def evaluate(clfs,rows,max_n):
 ok=0;n=0;orc=0
 for q,g in rows:
  ns,vals=ext_pool(q,max_n)
  if not vals: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in vals)
  cs=[(v,e) for v,e in vals.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs],dtype=np.float32)
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--neg-cap',type=int,default=20)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_n,a.neg_cap)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 n,ok,orc=evaluate(clfs,load(a.test),a.max_n)
 print(json.dumps({'n':n,'single':ok,'oracle':orc,'neg_cap':a.neg_cap}))
if __name__=='__main__': main()
