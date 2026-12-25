#!/usr/bin/env python3
"""v0.16a 候选池过滤 + feats2 集成 rerank：
只保留“所有中间结果都是非负整数”的表达式（train worked traces 里 gold 满足率高）。
过滤后池更小，期望 rerank 更准。train/val/locked 分离。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def _evaln(n):
 if isinstance(n,ast.Constant): return float(n.value)
 if isinstance(n,ast.UnaryOp): return -_evaln(n.operand)
 if isinstance(n,ast.BinOp):
  a,b=_evaln(n.left),_evaln(n.right)
  if isinstance(n.op,ast.Add): return a+b
  if isinstance(n.op,ast.Sub): return a-b
  if isinstance(n.op,ast.Mult): return a*b
  if isinstance(n.op,ast.Div): return a/b if b else float('nan')
 return float('nan')

def _inter(n,acc):
 if isinstance(n,ast.BinOp):
  _inter(n.left,acc); _inter(n.right,acc)
  try: acc.append(_evaln(n))
  except Exception: pass
 return acc

def keep(e):
 try: acc=_inter(ast.parse(e,mode='eval').body,[])
 except Exception: return False
 return bool(acc) and all(x==int(x) and x>=0 for x in acc)

def filt(allv):
 return {v:e for v,e in allv.items() if keep(e)}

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
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=filt(dp.enum(ns,a.max_n))
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=filt(dp.enum(ns,a.max_n))
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
