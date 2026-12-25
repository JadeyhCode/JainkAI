#!/usr/bin/env python3
"""v0.16a 算子序列先验：从 train worked traces 学 P(最终表达式算子序列 | 题干特征)。
多类分类（HistGB）；只用题干特征 + 题干数字个数；不碰 locked。"""
import ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute',
 'month','year','percent','%','per','each','more','less','left','remain','total',
 'altogether','together','times','share','split','average','difference','cost','price',
 'paid','spent','sold','bought','gave','used','remaining','how many','how much',
 'each day','each hour','per day','per hour','in all','altogether','more than','less than',
 'twice as many','half as many','how many more','how much more','left over','each week','each month']

def _last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 s=rec(t)
 return s if s else None

def qfeats(q):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 low=q.lower()
 f=[len(ns), len(set(ns))]
 if ns:
  f += [max(ns), min(ns), float(max(ns)==min(ns)), np.log1p(max(abs(x) for x in ns)),
        float(all(x==int(x) for x in ns)), sum(1 for x in ns if x<1), sum(1 for x in ns if x==1),
        float(any(abs(x-100)<1e-9 for x in ns)), float(any(abs(x-0.5)<1e-9 for x in ns)),
        float(any(abs(x-2)<1e-9 for x in ns)), float(any(abs(x-3)<1e-9 for x in ns))]
 else: f += [0.0]*11
 f += [1.0 if c in low else 0.0 for c in CUES]
 f += [float('$' in q), float('%' in q), float('/' in q), float('=' in q)]
 return f

def train(path='/mnt/models/v16a/train6000_clean.jsonl'):
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  e=_last_expr(d['answer'])
  if not e: continue
  s=opseq(e)
  if s is None: continue
  X.append(qfeats(d['question'])); Y.append(s)
 return np.array(X),Y

if __name__=='__main__':
 X,Y=train()
 print('rows',len(Y),'classes',len(set(Y)))
 from sklearn.ensemble import HistGradientBoostingClassifier
 c=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.1,max_depth=5,random_state=1)
 c.fit(X,Y)
 print('classes',list(c.classes_))
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0;top3=0;filt=0;filt_ok=0
  for r in rows:
   q=r['question']; e=_last_expr(r['answer']); k=opseq(e)
   pr=c.predict_proba([qfeats(q)])[0]
   order=c.classes_[np.argsort(-pr)]
   hit+=order[0]==k; top3+=k in order[:3]; n+=1
  print(p,'top1',hit,'/',n,'top3',top3)
