#!/usr/bin/env python3
"""v0.16a stacking 元学习器：
基模型 = clean 训练的 feats2 单种子模型（给出候选概率）；
元特征 = 基模型概率 + 候选结构特征（nops/叶数/是否题干数字/整数/非负/量级/使用全部数字）；
元学习器 = 小 HistGB，在 val1473 上训练（与 clean 不重合），locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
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

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def nops(e): return sum(e.count(o) for o in '+-*/')

def meta_feats(q,v,e,ns,p):
 lv=leaves(e); lvs=set(round(x,6) for x in lv); qs=set(round(x,6) for x in ns)
 return [p, float(v==int(v)), float(v>=0), float(any(abs(v-x)<1e-9 for x in ns)),
         float(v>max(ns)) if ns else 0.0, v/max(1,max(ns)) if ns else 0.0,
         float(nops(e)), float(len(lv)), float(len(lvs)),
         float(lvs>=qs), float(len(lvs & qs)), float(len(lvs - qs)),
         float(e.count('+')), float(e.count('-')), float(e.count('*')), float(e.count('/')),
         float(abs(v)<1e-9), float(abs(v-round(v))<1e-9)]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X); Y=np.array(Y); print('base rows',len(X),file=sys.stderr)
 base=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed)
 base.fit(X,Y)
 def meta_rows(rows):
  M=[];L=[];G=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=base.predict_proba(F)[:,1]
   for (v,e),pp in zip(cs,p):
    M.append(meta_feats(q,v,e,ns,float(pp))); L.append(1 if abs(v-g)<1e-6 else 0)
   G.append((cs,p,g))
  return np.array(M),np.array(L),G
 M,L,_=meta_rows(load(a.val))
 print('meta rows',len(M),'pos',L.sum(),file=sys.stderr)
 meta=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=4,random_state=1)
 meta.fit(M,L)
 for name,path in [('val',a.val),('test',a.test)]:
  _,_,G=meta_rows(load(path))
  ok=0;n=0
  for cs,p,g in G:
   q=None
   # rebuild meta features needs q; simpler: store them above
  print(name,'skip',file=sys.stderr)
 # proper eval
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;ok_base=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=base.predict_proba(F)[:,1]
   Mq=np.array([meta_feats(q,v,e,ns,float(pp)) for (v,e),pp in zip(cs,p)])
   pm=meta.predict_proba(Mq)[:,1]
   ok+=abs(cs[int(np.argmax(pm))][0]-g)<1e-9
   ok_base+=abs(cs[int(np.argmax(p))][0]-g)<1e-9
   n+=1
  print(json.dumps({'set':name,'meta':ok,'base':ok_base,'n':n}))
if __name__=='__main__': main()
