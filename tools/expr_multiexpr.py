#!/usr/bin/env python3
"""v0.16a 同值多表达式聚合 rerank：
DP 按值去重后每个值只留最短表达式；这里改为保留同值的多个表达式（最多 3 个不同结构），
对同一值的所有表达式概率取平均/最大，再看哪个值胜出。
训练/选择只用 train+dev，locked 只验收。"""
import argparse,json,re,sys,numpy as np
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

def enum_multi(nums,max_n=4,per_value=3):
 """枚举所有表达式，按值分组保留最多 per_value 个不同长度的表达式。"""
 from collections import defaultdict
 nums=nums[:max_n]; n=len(nums)
 if n==0: return {}
 best=defaultdict(dict)  # mask -> {value: [exprs]}
 for i in range(n):
  best[1<<i][dp.rnd(nums[i])]=[dp.fmt(nums[i])]
 for pc in range(2,n+1):
  for mask in range(1,1<<n):
   if bin(mask).count('1')!=pc: continue
   sub=(mask-1)&mask
   while sub:
    other=mask^sub
    if sub<other and other in best:
     for va,ea_list in best[sub].items():
      for vb,eb_list in best[other].items():
       for ea in ea_list:
        for eb in eb_list:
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
          if cur is None: best[mask][vr]=[e]
          elif len(cur)<per_value and e not in cur:
           cur.append(e)
    sub=(sub-1)&mask
 allv=defaultdict(list)
 for mask,d in best.items():
  for v,es in d.items():
   for e in es:
    if len(allv[v])<per_value and e not in allv[v]: allv[v].append(e)
 return dict(allv)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--per-value',type=int,default=3)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=enum_multi(ns,a.max_n,a.per_value)
  for v,es in allv.items():
   if abs(v)>1e9: continue
   for e in es:
    X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=enum_multi(ns,a.max_n,a.per_value)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   F=[];Vs=[]
   for v,es in allv.items():
    if abs(v)>1e9: continue
    for e in es:
     F.append(f2.feats2(q,v,e,ns)); Vs.append(v)
   F=np.array(F)
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   # 按值聚合（平均）
   agg={}
   for v,pp in zip(Vs,p): agg.setdefault(v,[]).append(float(pp))
   vbest=max(agg,key=lambda v: np.mean(agg[v]))
   ok+=abs(vbest-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
