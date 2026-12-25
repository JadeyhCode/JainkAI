#!/usr/bin/env python3
"""v0.16a 隐式常量候选 + 集成 rerank：DP 候选并入 expr_mult 的 twice/half/percent 候选。
特征 = 原有 rerank 特征 + 隐式因子特征。只在 train 上训练，val/locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_mult as em, expr_rerank as er
from sklearn.ensemble import HistGradientBoostingClassifier

MKEYS=['half','twice','double','third','quarter','dozen','percent','%','pair','couple']

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def cands(q,max_n=4):
 ns=dp.numbers(q); a=dp.enum(ns,max_n)
 if not a: return ns,{}
 vals=dict(a)
 for v,e in em.mult_cands(q,a).items():
  if v not in vals: vals[v]=e
 return ns,vals

def mfeats(q,v,e,ns):
 low=q.lower()
 s=e
 return [1.0 if 'half' in s or '/ 2' in s else 0.0,
         1.0 if 'twice' in s or '* 2' in s or '* 3' in s else 0.0,
         1.0 if '%' in s or 'percent' in s else 0.0,
         1.0 if '0.1' in s or '0.2' in s or '0.25' in s or '0.5' in s or '1.5' in s else 0.0,
         *[1.0 if k in low else 0.0 for k in MKEYS],
         int(v==round(v)), int(abs(v)<=1e6)]

def build(rows,max_n):
 X=[];Y=[]
 for q,g in rows:
  ns,vals=cands(q,max_n)
  for v,e in vals.items():
   if abs(v)>1e9: continue
   X.append(er.feats(q,v,e,ns)+mfeats(q,v,e,ns))
   Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def eval_set(clfs,rows,max_n):
 ok=0;n=0;oracle=0
 for q,g in rows:
  ns,vals=cands(q,max_n)
  if not vals: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in vals)
  cs=[(v,e) for v,e in vals.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns)+mfeats(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cs[int(np.argmax(p))][0]
  ok+=abs(v-g)<1e-6
 return n,ok,oracle

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--no-mult',action='store_true')
 a=ap.parse_args()
 global cands
 if a.no_mult:
  def cands(q,max_n=4):
   ns=dp.numbers(q); return ns,dp.enum(ns,max_n)
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_n)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=eval_set(clfs,load(path),a.max_n)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
