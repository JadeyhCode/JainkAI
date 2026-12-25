#!/usr/bin/env python3
"""v0.16a DP rerank 集成：多种子 HistGB 平均概率。"""
import argparse,ast,json,re,sys,numpy as np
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
def _evaln(n):
 if isinstance(n,ast.Constant): return float(n.value)
 if isinstance(n,ast.UnaryOp): return -_evaln(n.operand)
 if isinstance(n,ast.BinOp):
  a,b=_evaln(n.left),_evaln(n.right)
  if isinstance(n.op,ast.Add): return a+b
  if isinstance(n.op,ast.Sub): return a-b
  if isinstance(n.op,ast.Mult): return a*b
  if isinstance(n.op,ast.Div): return a/b if b else float('nan')

def _inter(n,acc):
 if isinstance(n,ast.BinOp):
  _inter(n.left,acc); _inter(n.right,acc)
  try: acc.append(_evaln(n))
  except Exception: pass
 return acc

def int_only(allv):
 """保留所有中间结果都是整数的表达式（训练里 75/76 gold 满足）。"""
 out={}
 for v,e in allv.items():
  try: acc=_inter(ast.parse(e,mode='eval').body,[])
  except Exception: continue
  if acc and all(x==int(x) for x in acc): out[v]=e
 return out

def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--seeds',default='1,2,3'); ap.add_argument('--int-only',action='store_true'); a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]; X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if a.int_only: allv=int_only(allv)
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
  if a.int_only: allv=int_only(allv)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns) for v,e in cands])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
