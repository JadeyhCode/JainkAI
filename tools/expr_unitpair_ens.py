#!/usr/bin/env python3
"""v0.16a 依存单位对特征 + feats2 集成 rerank（trees2 缓存）。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_unitpair as up
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def load_trees(p):
 out={}
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  out[d['question']]=d['trees']
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--trees-train',default='/mnt/models/v16a/train_trees2.jsonl')
 ap.add_argument('--trees-test',default='/mnt/models/v16a/locked_trees2.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 tt=load_trees(a.trees_train)
 tl=load_trees(a.trees_test)
 def fv(q,v,e,ns,trees):
  nu=up.num_unit_map(trees[0]) if trees else {}
  tu=up.q_target_unit(q)
  return f2.feats2(q,v,e,ns)+up.unit_pair_feats(q,e,ns,nu,tu)
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  trees=tt.get(q,[])
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns,trees)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 tl2=load_trees(a.trees_test)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   trees=tl2.get(q,[])
   F=np.array([fv(q,v,e,ns,trees) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
