#!/usr/bin/env python3
"""v0.16b 类型化 frame 抽取（目标 B，用缓存的 link-grammar 解析，不调用子进程）：
从 clause_links 构建：
  - quantities: [{value, unit, role, pos, neighbors}]
    角色来自链接邻居的动词/名词/介词：
      price  ← cost/paid/pay/price/spent/bought/sold/earns/$
      rate   ← per/each
      remain ← left/remain
      whole  ← total/altogether/together
      part   ← sold/gave/ate/used/spent/bought
    单位 ← 与数字直接相连的名词（排除停用词），回退到窗口启发式
  - relations: [('rate',v),('remain',...),('total',...),('percent',...),('times',v)]
纯符号，无学习；dev 调、locked 只验收。"""
import json,re,sys
sys.path.insert(0,'tools')
from link_dep import strip_pos
import expr_units as eu

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())
PRICE={'cost','costs','paid','pay','pays','price','prices','spent','spend','sells','sold','buy','buys','bought','earns','earn','charge','charges','charged','total','worth'}
REMAIN={'left','remain','remains','remaining'}
PART={'sold','sells','gave','gives','ate','eats','used','uses','spent','spend','bought','buys','took','takes','lost','loses','kept','keeps','dropped'}
WHOLE={'total','altogether','together','all'}
RATE={'per','each','every'}

def unit_word(w):
 b=strip_pos(w).lower()
 return b if re.fullmatch(r'[a-z]+',b) and b not in STOP else None

def frames_from_links(q,clause_links):
 out=[]; seen=set()
 if not clause_links: return out
 # 数字 -> 邻居 (link, word)
 adj={}
 for ls in clause_links:
  for l,k,r in ls:
   adj.setdefault(l,[]).append((k,r)); adj.setdefault(r,[]).append((k,l))
 numpat=re.compile(r'\d[\d,]*(?:\.\d+)?')
 for w in adj:
  b=strip_pos(w).strip('’')
  if not numpat.fullmatch(b): continue
  v=round(float(b.replace(',','')),6)
  if v in seen: continue
  seen.add(v)
  nbs=[(k,strip_pos(x).lower(),x) for k,x in adj[w]]
  names=[x for _,x,_ in nbs]
  role='quantity'
  if any(x in PRICE for x in names): role='price'
  elif any(x in RATE for x in names): role='rate'
  elif any(x in REMAIN for x in names): role='remain'
  elif any(x in WHOLE for x in names): role='whole'
  elif any(x in PART for x in names): role='part'
  unit=None
  for k,x,_ in nbs:
   u=unit_word(x)
   if u: unit=u; break
  if unit is None:
   # 回退窗口启发式
   for vv,uu,_ in eu.num_units(q):
    if abs(vv-v)<1e-9 and uu!='?': unit=uu; break
  out.append({'v':v,'unit':unit or '?','role':role,'nb':[(k,x) for k,x,_ in nbs][:6]})
 return out

def relations(q,fr):
 s=q.lower(); rel=[]
 if re.search(r'\b(per|each|every)\b',s): rel.append(('rate',None))
 if re.search(r'\b(left|remain|remains|remaining)\b',s): rel.append(('remain',None))
 if re.search(r'\b(total|altogether|together)\b',s): rel.append(('total',None))
 if '%' in q or 'percent' in s: rel.append(('percent',None))
 m=re.search(r'(\d+(?:\.\d+)?)\s*(?:times|×)',s)
 if m: rel.append(('times',float(m.group(1))))
 if 'twice' in s: rel.append(('times',2.0))
 if 'half' in s: rel.append(('times',0.5))
 return rel

def load_links(path):
 out={}
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  out[d['question']]=d.get('clause_links',[])
 return out

if __name__=='__main__':
 import argparse
 ap=argparse.ArgumentParser(); ap.add_argument('q'); ap.add_argument('--links',default='/mnt/models/v16a/locked_links.jsonl')
 a=ap.parse_args()
 L=load_links(a.links)
 print(json.dumps(frames_from_links(a.q,L.get(a.q,[])),ensure_ascii=False,indent=1))
