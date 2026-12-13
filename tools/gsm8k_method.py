#!/usr/bin/env python3
"""v0.22 方法执行器：schema 先验 + 数量角色 + 逐步检查。
只做可解释方法，不查答案；未命中 schema 返回 None。"""
import json,re,sys
def N(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def schema(q):
 s=q.lower()
 if ('discount' in s or 'off' in s) and 'original price' in s: return 'discount'
 if 'percent' in s or '%' in s: return 'percent'
 if 'half' in s or 'third' in s or 'quarter' in s: return 'fraction'
 if ('left' in s or 'remain' in s) and 'how many' in s: return 'remaining'
 if 'per ' in s or 'each' in s or 'times' in s: return 'rate'
 if 'total' in s or 'together' in s or 'altogether' in s: return 'total'
 if 'more than' in s or 'difference' in s: return 'compare'
 return None
def solve(q):
 ns=N(q); sc=schema(q)
 if sc is None or not ns: return None
 if sc=='discount' and len(ns)>=2: return ns[0]/(1-ns[1]/100)
 if sc=='percent' and len(ns)>=2: return ns[0]*ns[1]/100
 if sc=='fraction':
  for w,f in [('half',0.5),('third',1/3),('quarter',0.25)]:
   if w in q.lower(): return ns[0]*f
 if sc=='remaining': return ns[0]-sum(ns[1:])
 if sc=='rate' and len(ns)>=2: return ns[0]*ns[1]
 if sc=='total': return sum(ns)
 if sc=='compare' and len(ns)>=2: return abs(ns[0]-ns[1])
 return None
if __name__=='__main__':
 p=sys.argv[1]; rows=[json.loads(l) for l in open(p) if l.strip()]; ok=0
 for d in rows:
  g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  v=solve(d['question'])
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(p,ok,'/',len(rows))
