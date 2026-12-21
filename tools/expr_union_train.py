#!/usr/bin/env python3
"""v0.16b：在 4-子集并集池上训练 rerank（解决“训练池=前4池、推理池=并集池”分布不匹配）。
- 训练题：5–6 个数字的题（train6000 中 879 题），候选池 = 所有 4-子集 DP 并集；
- 特征：feats2 + 池内相对特征（expr_pool_rel）；
- 评估：locked 中 5–6 数字题用并集池，与前4池基线对比。
"""
import argparse,itertools,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_pool_rel as pr
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def union_pool(q):
 ns=dp.numbers(q)
 out={}
 for sub in itertools.combinations(ns,4):
  for v,e in dp.enum(list(sub),4).items():
   if v not in out or len(e)<len(out[v]): out[v]=e
 return ns,out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q)
  if not (5<=len(ns)<=6): continue
  ns2,allv=union_pool(q)
  if not allv: continue
  pf=pr.pool_feats(q,allv)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns2)+pr.pf_of(pf,v)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('union train rows',len(X),'pos',int(Y.sum()),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 # 评估 locked 5-6 数字题
 for name,path in [('locked','tests/data/gsm8k_holdout200.jsonl')]:
  ok=0;okb=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q)
   if not (5<=len(ns)<=6): continue
   n+=1
   a0=dp.enum(ns,4)
   cs0=[(v,e) for v,e in a0.items() if abs(v)<1e9]
   F0=np.array([f2.feats2(q,v,e,ns)+[0.0]*7 for v,e in cs0])
   p0=np.mean([c.predict_proba(F0)[:,1] for c in clfs],axis=0)
   okb+=abs(cs0[int(np.argmax(p0))][0]-g)<1e-6
   ns2,au=union_pool(q)
   cs=[(v,e) for v,e in au.items() if abs(v)<1e9]
   orc+=any(abs(v-g)<1e-6 for v,e in cs)
   pf=pr.pool_feats(q,au)
   F=np.array([f2.feats2(q,v,e,ns2)+pr.pf_of(pf,v) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(name,'n',n,'union-trained: first4-pool',okb,'union-pool',ok,'union oracle',orc,flush=True)
if __name__=='__main__': main()
