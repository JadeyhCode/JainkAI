#!/usr/bin/env python3
"""v0.16a DP rerank 集成：多种子 HistGB 平均概率。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er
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
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--seeds',default='1,2,3'); a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]; X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(er.feats(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s); c.fit(X,Y); clfs.append(c)
 ok=0;n=0;oracle=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns) for v,e in cands])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
