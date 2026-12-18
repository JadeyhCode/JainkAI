#!/usr/bin/env python3
"""v0.21 候选排序器：train gold 标候选对错，特征仅题干/候选/一致性；locked 验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import gsm8k_ruleexec as r, gsm8k_bag as bag
from gsm8k_verifier import score
KEYS=['how many','how much','total','together','left','remain','each',' per ','more than','times','half','percent','%']
def fvec(q,vals,method,value):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 x=float(value)
 f=[1.0]+[1.0 if m==method else 0.0 for m in ['g','r','c','p','role','sem','ilp','sum','sub','prod','ratio','max','min','sp','mul','pair','diff']]
 f += [1.0 if k in q.lower() else 0.0 for k in KEYS]
 f += [1.0 if u in q.lower() else 0.0 for u in ['dollars','$','percent','%','hours','days','miles','apples','eggs'] ]
 f += [min(len(ns),6)/6.0, abs(x-round(x))<1e-9, x>=0, score(q,x),
       (x/max(ns) if ns and max(ns) else 0), any(abs(x-n)<1e-9 for n in ns)]
 # 一致性
 from collections import Counter
 cnt=Counter(round(float(v),9) for v in vals.values())
 f += [cnt[round(x,9)]/max(1,len(vals)), len(vals)]
 return f
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def rows(q,gold,rr):
 vals=bag.cands(q,[],rr)
 if not vals: return []
 return [(fvec(q,vals,k,v),1.0 if abs(float(v)-gold)<1e-6 else 0.0,k,v) for k,v in vals.items()]
def train(path):
 rr=r.train_rules('/tmp/gsm8k_train_full.jsonl'); X=[];Y=[]
 for q,g in load(path):
  for f,y,_,_ in rows(q,g,rr): X.append(f);Y.append(y)
 X=np.array(X);Y=np.array(Y); mu=X.mean(0); sd=X.std(0)+1e-9; X=(X-mu)/sd
 w=np.zeros(X.shape[1]); b=0.0; lr=0.2
 for it in range(300):
  z=X@w+b; p=1/(1+np.exp(-np.clip(z,-50,50)))
  gw=X.T@((p-Y)*np.where(Y>0,20,1))/len(Y)+0.001*w; gb=((p-Y)*np.where(Y>0,20,1)).mean()
  w-=lr*gw; b-=lr*gb
 return w,b,mu,sd,rr
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 w,b,mu,sd,rr=train(a.train); ok=0;n=0; hit=0
 for q,gold in load(a.test):
  n+=1; vals=bag.cands(q,[],rr)
  if not vals: continue
  best=None
  for k,v in vals.items():
   f=np.array(fvec(q,vals,k,v)); z=(f-mu)/sd@w+b
   if best is None or z>best[0]: best=(z,v)
  hit+= any(abs(float(v)-gold)<1e-6 for v in vals.values())
  if best and abs(float(best[1])-gold)<1e-6: ok+=1
 print(json.dumps({'n':n,'single':ok,'oracle':hit},ensure_ascii=False))
if __name__=='__main__': main()
