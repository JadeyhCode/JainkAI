#!/usr/bin/env python3
"""v0.16a 任意子集 DP 候选 + 集成 rerank：候选池允许题干数字的任意 k<=4 子集。
特征仍用题干全部数字（叶值匹配、使用率等）。train/val/locked 分离。"""
import argparse,itertools,json,re,sys,numpy as np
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

def cands(q,max_k=4):
 ns=dp.numbers(q); best={}; n=len(ns)
 for k in range(1,min(max_k,n)+1):
  for idxs in itertools.combinations(range(n),k):
   sub=[ns[i] for i in idxs]
   a=dp.enum(sub,k)
   for v,e in a.items():
    if v not in best or len(e)<len(best[v]): best[v]=e
 return ns,best

def build(data,max_k):
 X=[];Y=[]
 for q,g in data:
  ns,allv=cands(q,max_k)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def evaluate(clfs,data,max_k):
 ok=0;n=0;orc=0
 for q,g in data:
  ns,allv=cands(q,max_k)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-k',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--iter',type=int,default=150)
 ap.add_argument('--lr',type=float,default=0.08)
 ap.add_argument('--depth',type=int,default=6)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_k)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(clfs,load(path),a.max_k)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
