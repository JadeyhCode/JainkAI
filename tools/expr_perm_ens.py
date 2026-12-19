#!/usr/bin/env python3
"""v0.16a 排列 DP + feats2 集成 rerank：
DP 在减/除时尝试两种操作数顺序（a-b 与 b-a，a/b 与 b/a），候选池更大但覆盖更高。
train+dev 训练，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from collections import defaultdict
from sklearn.ensemble import HistGradientBoostingClassifier

def enum_perm(nums,max_n=4):
 nums=nums[:max_n]; n=len(nums)
 if n==0: return {}
 best=defaultdict(dict)
 for i in range(n):
  best[1<<i][dp.rnd(nums[i])]=dp.fmt(nums[i])
 for pc in range(2,n+1):
  for mask in range(1,1<<n):
   if bin(mask).count('1')!=pc: continue
   sub=(mask-1)&mask
   while sub:
    other=mask^sub
    if other in best:
     for va,ea in best[sub].items():
      for vb,eb in best[other].items():
       for o in '+-*/':
        if o=='+': v=va+vb
        elif o=='-': v=va-vb
        elif o=='*': v=va*vb
        else:
         if vb==0: continue
         v=va/vb
        vr=dp.rnd(v)
        if vr is None: continue
        e=f'({ea} {o} {eb})'
        cur=best[mask].get(vr)
        if cur is None or len(e)<len(cur): best[mask][vr]=e
    sub=(sub-1)&mask
 allv={}
 for mask,d in best.items():
  for v,e in d.items():
   if v not in allv or len(e)<len(allv[v]): allv[v]=e
 return allv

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
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=enum_perm(ns,a.max_n)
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
   ns=dp.numbers(q); allv=enum_perm(ns,a.max_n)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
