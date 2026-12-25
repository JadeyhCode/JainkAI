#!/usr/bin/env python3
"""v0.30 非神经随机森林 selector：候选级分类，train gold 标对错。"""
import argparse,json,re,sys,random,numpy as np
sys.path.insert(0,'tools')
import gsm8k_ruleexec as r, gsm8k_bag as bag, gsm8k_rank as rk
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def cand_rows(q,gold,rules):
 vals=bag.cands(q,[],rules); rows=[]
 for k,v in vals.items():
  if v is None: continue
  rows.append((rk.fvec(q,vals,k,v),1.0 if abs(float(v)-gold)<1e-6 else 0.0,v))
 return rows
def build(X,Y,rng,maxd=4,minn=8):
 if len(X)<minn or maxd<=0 or Y.mean()<0.02 or Y.mean()>0.98: return ('leaf',float(Y.mean()))
 feats=rng.sample(range(X.shape[1]),max(1,int(np.sqrt(X.shape[1]))+3)); best=None
 for f in feats:
  qs=np.quantile(X[:,f],[.25,.5,.75])
  for t in qs:
   m=X[:,f]<=t
   if m.sum()<minn or (~m).sum()<minn: continue
   # weighted gini
   def g(y): p=y.mean(); return p*(1-p)*len(y)
   gain=g(Y)-g(Y[m])-g(Y[~m])
   if best is None or gain>best[0]: best=(gain,f,t)
 if not best: return ('leaf',float(Y.mean()))
 _,f,t=best; m=X[:,f]<=t
 return ('node',f,t,build(X[m],Y[m],rng,maxd-1,minn),build(X[~m],Y[~m],rng,maxd-1,minn))
def pred(t,f):
 while t[0]=='node':
  t=t[3] if f[t[1]]<=t[2] else t[4]
 return t[1]
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); ap.add_argument('--trees',type=int,default=30); a=ap.parse_args()
 rules=r.train_rules(a.train); rng=random.Random(7); tr=load(a.train)
 X=[];Y=[]
 for q,g in tr:
  for f,y,v in cand_rows(q,g,rules): X.append(f);Y.append(y)
 X=np.array(X);Y=np.array(Y); mu=X.mean(0);sd=X.std(0)+1e-9;X=(X-mu)/sd
 trees=[]
 for _ in range(a.trees):
  idx=rng.choices(range(len(X)),k=len(X)); trees.append(build(X[idx],Y[idx],rng))
 ok=0;n=0;hit=0
 for q,gold in load(a.test):
  n+=1; vals=bag.cands(q,[],rules)
  if not vals: continue
  hit+=any(abs(float(v)-gold)<1e-6 for v in vals.values() if v is not None)
  best=None
  for k,v in vals.items():
   if v is None: continue
   f=np.array(rk.fvec(q,vals,k,v)); sc=np.mean([pred(t,(f-mu)/sd) for t in trees])
   if best is None or sc>best[0]: best=(sc,v)
  if best and abs(float(best[1])-gold)<1e-6: ok+=1
 print(json.dumps({'n':n,'single':ok,'oracle':hit},ensure_ascii=False))
if __name__=='__main__': main()
