#!/usr/bin/env python3
"""v0.16a 倍数/百分比候选：times/half/percent 题型生成隐式候选。"""
import json,re,sys
sys.path.insert(0,'tools')
import expr_dp as dp
def mult_cands(q,allv):
 s=q.lower(); out={}
 for v,e in allv.items():
  out.setdefault(v,e)
  if 'twice' in s or 'times' in s:
   for v2,e2 in list(allv.items()):
    for f in (2.0,3.0):
     k=round(v2*f,6)
     if k not in out: out[k]=f'({e2} * {f})'
  if 'half' in s:
   for v2,e2 in list(allv.items()):
    k=round(v2/2,6)
    if k not in out: out[k]=f'({e2} / 2)'
  if '%' in q or 'percent' in s:
   for v2,e2 in list(allv.items()):
    for f in (0.1,0.2,0.25,0.5,1.0,1.5):
     k=round(v2*f,6)
     if k not in out: out[k]=f'({e2} * {f})'
 return out
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
if __name__=='__main__':
 for p in sys.argv[1:]:
  rows=load(p); hit=0;tot=0
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   tot+=1; mc=mult_cands(q,allv)
   if any(abs(v-g)<1e-6 for v in mc): hit+=1
  print(p,'mult oracle',hit,'/',tot)
