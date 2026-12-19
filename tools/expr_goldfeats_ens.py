#!/usr/bin/env python3
"""v0.16a 答案量级先验 + feats2 集成 rerank。
先验模型只从 train worked traces 学“答案与题干的关系”，候选值作为特征；不碰 locked。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_goldfeats as gf
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

class Prior:
 def __init__(self):
  X,Y=gf.train()
  self.c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=5,random_state=1)
  self.c.fit(X,Y)
  self._cache={}
 def batch(self,q,vals):
  """一次批量预测同一题所有候选值的先验概率。"""
  if q in self._cache:
   cache=self._cache[q]
   return np.array([cache.get(round(v,6),0.0) for v in vals])
  ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  if not ns:
   self._cache[q]={}; return np.zeros(len(vals))
  base=gf.qfeats(q)
  F=[]
  for v in vals:
   F.append(base+[v,abs(v),float(v==int(v)),float(v>=0),np.log1p(abs(v)),
                   float(any(abs(v-x)<1e-9 for x in ns)),v/max(1,max(ns)),
                   float(v>max(ns)),float(v<min(ns))])
  P=self.c.predict_proba(np.array(F))[:,1]
  self._cache[q]={round(v,6):float(p) for v,p in zip(vals,P)}
  return P

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 pr=Prior()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  P=pr.batch(q,[v for v,e in cs])
  for (v,e),pp in zip(cs,P):
   X.append(f2.feats2(q,v,e,ns)+[float(pp),float(np.log(pp+1e-9)),float(pp>0.5),float(pp>0.9)]); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   P=pr.batch(q,[v for v,e in cs])
   F=np.array([f2.feats2(q,v,e,ns)+[float(pp),float(np.log(pp+1e-9)),float(pp>0.5),float(pp>0.9)] for (v,e),pp in zip(cs,P)])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
