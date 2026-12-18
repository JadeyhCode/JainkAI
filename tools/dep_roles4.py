#!/usr/bin/env python3
"""v0.16a links -> 数字角色 v4：数字经链接连到动词/名词，再判角色。"""
import re,sys
sys.path.insert(0,'tools')
from link_dep import strip_pos
NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,'eleven':11,'twelve':12,'twenty':20,'thirty':30,'forty':40,'fifty':50,'hundred':100}
PRICE_VERBS={'cost','costs','paid','pay','pays','price','spent','spend','sells','sold','buy','buys','bought','earns','earn'}
REMAIN_VERBS={'left','remain','remains','remaining'}
def val(w):
 b=strip_pos(w).strip('’')
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 if b.lower() in NUMW: return float(NUMW[b.lower()])
 return None
def is_money(w): return strip_pos(w) in ('$','dollar','dollars','cent','cents')
def is_unit(w):
 b=strip_pos(w).lower()
 return b in set('dollars dollar cents cent eggs egg cookies cookie hours hour minutes minute days day weeks week miles mile meters feet pounds pound kg liters liter apples apple students student people tickets ticket books book pens pen pencils pencil percent'.split())
def roles_from_clause_links(clause_links):
 out=[]
 for ls in clause_links:
  # 邻接图
  adj={}
  for l,k,r in ls:
   adj.setdefault(l,[]).append((k,r)); adj.setdefault(r,[]).append((k,l))
  for w in list(adj):
   v=val(w)
   if v is None: continue
   nb=[(k,strip_pos(x).lower(),x) for k,x in adj[w]]
   names=[x for _,x,_ in nb]
   role='quantity'
   if any(x in PRICE_VERBS for x in names) or any('$'==strip_pos(x) for _,_,x in nb): role='price'
   elif any(x in ('per','each') for x in names): role='rate'
   elif any(x in REMAIN_VERBS for x in names): role='remain'
   elif any(x in ('total','altogether','together') for x in names): role='whole'
   unit=next((x for x in names if is_unit(x)),'unknown')
   out.append({'v':v,'role':role,'unit':unit,'nb':nb[:4]})
 return out
if __name__=='__main__':
 import json
 rows=[json.loads(l) for l in open(sys.argv[1])]
 for r in rows[:3]:
  print('Q',r['question'][:70]); print(roles_from_clause_links(r['clause_links'])[:5])
