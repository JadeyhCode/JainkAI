#!/usr/bin/env python3
"""v0.16a 叶数先验 + feats2 集成 rerank：
从 train worked traces 学 P(最终表达式叶数 k | 题干)，作为候选特征（k=1..6）。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_leafcount as lc
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

class LeafPrior:
 def __init__(self):
  X,Y=lc.train(); 
  from sklearn.ensemble import HistGradientBoostingClassifier
  self.cls=[int(c) for c in sorted(set(Y.tolist()))]
  self.c=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.1,max_depth=4,random_state=1)
  self.c.fit(X,Y); self._cache={}
 def feats(self,q,e):
  if q in self._cache: P=self._cache[q]
  else:
   pr=self.c.predict_proba([lc.qfeats(q)])[0]
   P={k:0.0 for k in self.cls}
   for k,p in zip(self.c.classes_,pr): P[int(k)]=float(p)
   self._cache[q]=P
  k=len(leaves(e))
  vec=[P.get(i,0.0) for i in range(1,7)]
  return vec+[P.get(k,0.0), 1.0 if k in (2,3) else 0.0, float(k)]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 lp=LeafPrior()
 def fv(q,v,e,ns): return f2.feats2(q,v,e,ns)+lp.feats(q,e)
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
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
   F=np.array([fv(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
