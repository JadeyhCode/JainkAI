#!/usr/bin/env python3
"""v0.16b 池内相对特征 + train+dev 训练（对齐原 14 配置），3 种子。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_pool_rel as pr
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
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  pf=pr.pool_feats(q,allv)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)+pr.pf_of(pf,v)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 ok=0;n=0
 for q,g in load('tests/data/gsm8k_holdout200.jsonl'):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  pf=pr.pool_feats(q,allv)
  F=np.array([f2.feats2(q,v,e,ns)+pr.pf_of(pf,v) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6; n+=1
 print('locked train+dev 3-seed pool-rel',ok,'/',n,flush=True)
if __name__=='__main__': main()
