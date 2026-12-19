#!/usr/bin/env python3
"""v0.16a 叶数先验：从 train worked traces 学 P(最终表达式的叶子数 | 题干特征)。
只用题干（数字个数/量级/关键词）；纯符号特征 + 逻辑回归/HistGB。"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute',
 'month','year','percent','%','per','each','more','less','left','remain','total',
 'altogether','together','times','share','split','average','difference','cost','price',
 'paid','spent','sold','bought','gave','used','remaining','how many','how much',
 'twice as many','half as many','more than','less than']

def _last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def _leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def qfeats(q):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 low=q.lower()
 f=[len(ns), len(set(ns))]
 if ns:
  f += [max(ns), min(ns), float(max(ns)==min(ns)), np.log1p(max(abs(x) for x in ns)),
        float(all(x==int(x) for x in ns)), sum(1 for x in ns if x<1), sum(1 for x in ns if x==1),
        float(any(abs(x-100)<1e-9 for x in ns)), float(any(abs(x-0.5)<1e-9 for x in ns))]
 else: f += [0.0]*9
 f += [1.0 if c in low else 0.0 for c in CUES]
 f += [float('$' in q), float('%' in q), float('/' in q)]
 return f

def train(path='/mnt/models/v16a/train6000_clean.jsonl'):
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  e=_last_expr(d['answer'])
  if not e: continue
  k=len(_leaves(e))
  if k<1 or k>6: continue
  X.append(qfeats(d['question'])); Y.append(k)
 return np.array(X),np.array(Y)

if __name__=='__main__':
 X,Y=train()
 from sklearn.ensemble import HistGradientBoostingClassifier
 c=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.1,max_depth=4,random_state=1)
 c.fit(X,Y)
 import collections
 print('train leaf-count dist',collections.Counter(Y.tolist()))
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0;top2=0
  for r in rows:
   q=r['question']; e=_last_expr(r['answer']); k=len(_leaves(e))
   pr=c.predict_proba([qfeats(q)])[0]
   order=c.classes_[np.argsort(-pr)]
   hit+=order[0]==k; top2+=k in order[:2]; n+=1
  print(p,'top1',hit,'/',n,'top2',top2)
