#!/usr/bin/env python3
"""v0.16a 诚实种子选择：train6000_clean 训练单种子 feats2 模型，
在 val1473（与 train 不重合）上评估并选种子，locked 只验收。
用法：python3 tools/expr_seed_val.py --seed N"""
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

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--seed',type=int,required=True)
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 a=ap.parse_args()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X); Y=np.array(Y)
 c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed)
 c.fit(X,Y)
 res={'seed':a.seed}
 for name,path in [('val','/mnt/models/v16a/val1473.jsonl'),('locked','tests/data/gsm8k_holdout200.jsonl')]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=c.predict_proba(F)[:,1]
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  res[name]=ok; res[name+'_n']=n; res[name+'_oracle']=orc
 print(json.dumps(res))
if __name__=='__main__': main()
