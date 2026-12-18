#!/usr/bin/env python3
"""v0.16a 关系图生成表达式：links 里 数字-NM/ND/AN/Op 关系 -> 操作数与算子候选。
不是枚举所有表达式；从结构关系直接生成候选表达式。"""
import json,re,sys,ast
sys.path.insert(0,'tools')
from link_dep import strip_pos
NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,'eleven':11,'twelve':12,'twenty':20,'thirty':30,'forty':40,'fifty':50,'hundred':100}
def val(w):
 b=strip_pos(w).strip('’')
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 if b.lower() in NUMW: return float(NUMW[b.lower()])
 return None
def op_of_link(link):
 l=link.lower()
 if l.startswith(('op','o')): return '*'  # 动词的宾语/受事：数量与动词关系
 if l.startswith('nm'): return '+'  # 数字修饰数量（$5 -> 5）
 if l.startswith('an'): return '+'  # 数量修饰名词
 return None
def number_nodes(clause_links):
 """返回每个数字节点及其邻接链接。"""
 adj={}
 for ls in clause_links:
  for l,k,r in ls:
   adj.setdefault(l,[]).append((k,r)); adj.setdefault(r,[]).append((k,l))
 nums={}
 for w in adj:
  v=val(w)
  if v is not None: nums[w]=v
 return nums,adj
def gen_candidates(q,clause_links):
 nums,adj=number_nodes(clause_links)
 if not nums: return {}
 # 数字之间的关系：共享同一动词或同一名词
 cands={}
 for w,v in nums.items():
  cands.setdefault(v, strip_pos(w))
 # 两个数字在同一动词下 -> 乘/加/减/除
 ws=list(nums.items())
 for i in range(len(ws)):
  for j in range(i+1,len(ws)):
   a,va=ws[i]; b,vb=ws[j]
   na={strip_pos(x).lower() for _,x in adj.get(a,[])}
   nb={strip_pos(x).lower() for _,x in adj.get(b,[])}
   if na & nb:
    shared=na & nb
    ops=['*','+']
    if any('cost' in x or 'sold' in x or 'left' in x or 'remain' in x for x in shared): ops=['*','-']
    for o in ops:
     val2=va*vb if o=='*' else (va+vb if o=='+' else va-vb)
     cands.setdefault(round(val2,6), f'({va} {o} {vb})')
 return cands
if __name__=='__main__':
 rows=[json.loads(l) for l in open(sys.argv[1])]
 print(gen_candidates(rows[0]['question'],rows[0]['clause_links']))
