#!/usr/bin/env python3
"""v0.16a 训练数据多样集成：clean(6000) 与 full(train+dev 7673) 各训 3 种子，
概率平均。locked 只验收。"""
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

def build(data,max_n):
 X=[];Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--clean',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--full',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 models=[]
 for name,path in [('clean',a.clean),('full',a.full)]:
  X,Y=build(load(path),a.max_n); print(name,'rows',len(X),file=sys.stderr)
  for s in seeds:
   c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
   c.fit(X,Y); models.append((name,c))
 ok=0;n=0;orc=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  P=np.mean([c.predict_proba(F)[:,1] for _,c in models],axis=0)
  v=cs[int(np.argmax(P))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':orc,'models':len(models)}))
if __name__=='__main__': main()
