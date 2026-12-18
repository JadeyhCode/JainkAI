#!/usr/bin/env python3
"""v0.16a 依存 links -> 数字角色：数字修饰的名词/动词/介词短语。"""
import json,re,sys
sys.path.insert(0,'tools')
from link_dep import parse_links, strip_pos
NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,'eleven':11,'twelve':12,'twenty':20,'thirty':30,'forty':40,'fifty':50}
def val(w):
 b=strip_pos(w)
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 if b.lower() in NUMW: return float(NUMW[b.lower()])
 return None
def is_unit(w):
 b=strip_pos(w).lower()
 return b in set('dollars dollar cents cent eggs egg cookies cookie hours hour minutes minute days day weeks week miles mile meters feet pounds pound kg liters liter apples apple students student people tickets ticket books book pens pen pencils pencil percent'.split())
def roles_for_text(text):
 ls=parse_links(text)
 if not ls: return []
 out=[]
 # 数字节点
 nums=[w for _,_,w in ls if val(w) is not None]
 for n in nums:
  v=val(n); rel=[]
  for l,k,r in ls:
   if l==n: rel.append((k,strip_pos(r).lower()))
   if r==n: rel.append((k,strip_pos(l).lower()))
  names=[x for _,x in rel]
  role='quantity'
  # 数字修饰的名词/动词
  for k,x in rel:
   if x in ('cost','costs','price','paid','pay','sells','sold','spent','bought'): role='price'
  for k,x in rel:
   if x in ('per','each'): role='rate'
  if any(x in names for x in ['left','remain','remaining','remainder']): role='remain'
  if any(x in names for x in ['total','altogether','together']): role='whole'
  unit=next((x for x in names if is_unit(x)),'unknown')
  out.append({'v':v,'role':role,'unit':unit,'rel':rel[:4]})
 return out
if __name__=='__main__':
 text='One glass costs $5, but every second glass costs only 60% of the price.'
 for r in roles_for_text(text): print(r)
