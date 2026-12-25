#!/usr/bin/env python3
"""v0.16a 表达式子集 DP：数字任意分组组合 + - * /，按值去重，保留最短表达式。
用于 oracle 覆盖与 rerank 候选生成。"""
import json,re,sys
from functools import lru_cache
def numbers(q):
 return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def rnd(v):
 if abs(v)>1e12: return None
 return round(v,6)
def enum(nums,max_n=5):
 nums=nums[:max_n]; n=len(nums)
 if n==0: return {}
 if n>max_n: n=max_n
 dp={}
 for i in range(n):
  v=rnd(nums[i]); dp[(1<<i,v)]=fmt(nums[i])
 for mask in range(1,1<<n):
  pass
 # iterative by popcount
 from collections import defaultdict
 best=defaultdict(dict)  # mask -> {value: expr}
 for i in range(n):
  best[1<<i][rnd(nums[i])]=fmt(nums[i])
 for pc in range(2,n+1):
  for mask in range(1,1<<n):
   if bin(mask).count('1')!=pc: continue
   sub=(mask-1)&mask
   while sub:
    other=mask^sub
    if sub<other and other in best:
     for va,ea in best[sub].items():
      for vb,eb in best[other].items():
       for o in '+-*/':
        if o=='+': v=va+vb
        elif o=='-': v=va-vb
        elif o=='*': v=va*vb
        else:
         if vb==0: continue
         v=va/vb
        vr=rnd(v)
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
def fmt(x): return str(int(x)) if x==int(x) else str(x)
def oracle(path,max_n=5):
 rows=[json.loads(l) for l in open(path) if l.strip()]; hit=0;tot=0
 for d in rows:
  ns=numbers(d['question']); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  if not ns: continue
  tot+=1; allv=enum(ns,max_n)
  if any(abs(v-gold)<1e-6 for v in allv): hit+=1
 print(path,'DP oracle',hit,'/',tot,'max_n',max_n)
if __name__=='__main__':
 for p in sys.argv[1:]:
  oracle(p,4); oracle(p,5)
