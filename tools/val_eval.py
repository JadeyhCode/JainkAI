#!/usr/bin/env python3
"""v0.16a val 评估：在 val1473 上选配置，避免 dev 小样本偏差。"""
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
 ap=argparse.ArgumentParser(); ap.add_argument('--train',default='/mnt/models/v16a/train6000.jsonl'); ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--feats',default='base'); a=ap.parse_args()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(er.feats(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1).fit(X,Y)
 ok=0;n=0;oracle=0
 for q,g in load(a.val):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns) for v,e in cands]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
