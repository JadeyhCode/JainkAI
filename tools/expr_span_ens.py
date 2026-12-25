#!/usr/bin/env python3
"""v0.16a span 特征 6 种子 vs 基线对比（干净协议）。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_sim_span as ss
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
 ap.add_argument('--seeds',default='1,2,3,4,5,6')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 Xs=[];Xb=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   b=f2.feats2(q,v,e,ns); Xb.append(b); Xs.append(b+ss.span_feats(q,e)); Y.append(1 if abs(v-g)<1e-6 else 0)
 Xs=np.array(Xs);Xb=np.array(Xb);Y=np.array(Y); print('rows',len(Xs),flush=True)
 for name,path in [('val',a.val),('test',a.test)]:
  cache=[]
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   cache.append((q,g,cs,np.array([f2.feats2(q,v,e,ns) for v,e in cs]),np.array([f2.feats2(q,v,e,ns)+ss.span_feats(q,e) for v,e in cs])))
  for tag,XX,idx in [('span',Xs,4),('base',Xb,3)]:
   clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(XX,Y) for s in seeds]
   ok=0
   for item in cache:
    q,g,cs,Fb,Fs=item; FF=item[idx]
    p=np.mean([c.predict_proba(FF)[:,1] for c in clfs],axis=0)
    ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
   print(name,tag,ok,flush=True)
if __name__=='__main__': main()
