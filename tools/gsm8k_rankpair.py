#!/usr/bin/env python3
"""v0.21 pairwise candidate ranker：正候选分数高于负候选。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import gsm8k_rank as rk, gsm8k_bag as bag, gsm8k_ruleexec as r
def groups(path,rr):
 out=[]
 for q,g in rk.load(path):
  rows=rk.rows(q,g,rr)
  pos=[f for f,y,_,_ in rows if y>0]
  neg=[f for f,y,_,_ in rows if y<=0]
  if pos and neg: out.append((pos,neg))
 return out
def train(path):
 rr=r.train_rules('/tmp/gsm8k_train_full.jsonl'); G=groups(path,rr)
 X=[];Y=[]
 for pos,neg in G:
  for p in pos:
   for n in neg[:20]: X.append([a-b for a,b in zip(p,n)]); Y.append(1.0)
 X=np.array(X);Y=np.array(Y); mu=X.mean(0);sd=X.std(0)+1e-9;Z=(X-mu)/sd
 w=np.zeros(Z.shape[1]);lr=0.5
 for it in range(300):
  p=1/(1+np.exp(-np.clip(Z@w,-50,50))); w-=lr*(Z.T@(p-Y)/len(Y)+0.001*w)
 return w,mu,sd,rr
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_dev.jsonl'); a=ap.parse_args()
 w,mu,sd,rr=train(a.train); ok=0;n=0;hit=0
 for q,gold in rk.load(a.test):
  n+=1; vals=bag.cands(q,[],rr)
  if not vals: continue
  hit+=any(abs(float(v)-gold)<1e-6 for v in vals.values())
  best=None
  for k,v in vals.items():
   f=np.array(rk.fvec(q,vals,k,v)); z=((f-mu)/sd)@w
   if best is None or z>best[0]: best=(z,v)
  if best and abs(float(best[1])-gold)<1e-6: ok+=1
 print(json.dumps({'n':n,'single':ok,'oracle':hit},ensure_ascii=False))
if __name__=='__main__': main()
