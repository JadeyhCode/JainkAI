#!/usr/bin/env python3
"""v0.16a 表达式枚举：题干数字 -> 所有二元表达式树（+ - * /），记录值与结构。
用于 oracle 覆盖测量与 rerank。"""
import json,re,sys,itertools
from fractions import Fraction
def numbers(q):
 return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def enum_exprs(nums,max_n=5,ops='+-*/'):
 nums=nums[:max_n]; n=len(nums)
 if n==0: return []
 if n==1: return [(nums[0], str(nums[0]))]
 from functools import lru_cache
 def build(vals):
  if len(vals)==1: return [(vals[0], str(vals[0]))]
  out=[]
  for cut in range(1,len(vals)):
   for lv,ls in build(vals[:cut]):
    for rv,rs in build(vals[cut:]):
     for o in ops:
      if o=='+': out.append((lv+rv,f'({ls} + {rs})'))
      elif o=='-': out.append((lv-rv,f'({ls} - {rs})'))
      elif o=='*': out.append((lv*rv,f'({ls} * {rs})'))
      elif o=='/':
       if rv!=0: out.append((lv/rv,f'({ls} / {rs})'))
  return out
 return build(nums)
def oracle(path,max_n=5):
 rows=[json.loads(l) for l in open(path) if l.strip()]; hit=0;tot=0
 for d in rows:
  ns=numbers(d['question']); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  if not ns: continue
  es=enum_exprs(ns,max_n); tot+=1
  if any(abs(v-gold)<1e-6 for v,_ in es): hit+=1
 print(path,'oracle',hit,'/',tot,'max_n',max_n)
if __name__=='__main__':
 for p in sys.argv[1:]:
  for mn in (3,4,5):
   oracle(p,mn)
