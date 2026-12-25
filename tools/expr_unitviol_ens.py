#!/usr/bin/env python3
"""v0.16a feats2 + 单位违规特征 3 种子集成（clean 协议），val/locked 对比基线。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_units as eu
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
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 def fv(q,v,e,ns,unit=True):
  return f2.feats2(q,v,e,ns)+(eu.unit_feats(q,e) if unit else [])
 X=[];Y=[];Xb=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns,True)); Xb.append(fv(q,v,e,ns,False)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Xb=np.array(Xb);Y=np.array(Y); print('rows',len(X),flush=True)
 for name,path in [('val',a.val),('test',a.test)]:
  rows=load(path); cache=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   cache.append((q,g,cs,np.array([fv(q,v,e,ns,True) for v,e in cs]),np.array([fv(q,v,e,ns,False) for v,e in cs])))
  for tag,XX in [('unit',X),('base',Xb)]:
   ok=0
   for s in seeds:
    c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(XX,Y)
    p=np.mean([c.predict_proba([(q,g,cs,F,FB)[4 if tag=='base' else 3]][0]) for q,g,cs,F,FB in cache],axis=0) if False else None
    # accumulate properly below
   clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(XX,Y) for s in seeds]
   for q,g,cs,F,FB in cache:
    FF=FB if tag=='base' else F
    p=np.mean([c.predict_proba(FF)[:,1] for c in clfs],axis=0)
    ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
   print(name,tag,ok,flush=True)
if __name__=='__main__': main()
