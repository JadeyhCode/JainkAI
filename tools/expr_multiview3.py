#!/usr/bin/env python3
"""v0.16a 三视图概率平均：feats2 + feats9(usage 集合) + feats10(聚合匹配)。
train+dev 训练，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_feats9 as f9, expr_feats10 as f10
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
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 us=f9.UsageSet(a.train)
 def views(q,v,e,ns):
  base=f2.feats2(q,v,e,ns)
  return base, base+us.feats(q,e,ns), f10.feats10(q,v,e,ns)
 rows=load(a.train)
 models=[]
 for i in range(3):
  X=[];Y=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(views(q,v,e,ns)[i]); Y.append(1 if abs(v-g)<1e-6 else 0)
  X=np.array(X,dtype=np.float32); Y=np.array(Y)
  clfs=[]
  for s in seeds:
   c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
   c.fit(X,Y); clfs.append(c)
  models.append(clfs)
  print('view',i,'rows',len(X),'dim',X.shape[1],file=sys.stderr)
  del X,Y
 ok=0;n=0;orc=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  ps=[]
  for i in range(3):
   F=np.array([views(q,v,e,ns)[i] for v,e in cs],dtype=np.float32)
   ps.append(np.mean([c.predict_proba(F)[:,1] for c in models[i]],axis=0))
  p=np.mean(ps,axis=0)
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
