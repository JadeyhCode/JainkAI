#!/usr/bin/env python3
"""v0.16a 结构化 ILP + 依存 links：
从 train worked traces 学 (角色对) -> 算子 的规则（只学算子，不学答案）。
对候选表达式的每个内部节点，用其左右子树的“数字角色集合”查规则，
统计规则命中/冲突作为特征，让 rerank 用结构化关系而非纯数值特征。
角色来自 link-grammar 依存 links（train_links/dev_links/locked_links 缓存）。"""
import ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
from link_dep import strip_pos

PRICE={'cost','costs','paid','pay','pays','price','spent','spend','sells','sold','buy','buys','bought','earns','earn'}
REMAIN={'left','remain','remains','remaining'}
TOTAL={'total','altogether','together'}
RATE={'per','each'}

def _val(w):
 b=strip_pos(w).strip('’')
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 return None

def num_roles(clause_links):
 """数字 -> 角色集合（基于邻接链接标签与邻居词）。"""
 roles={}
 for ls in clause_links:
  adj={}
  for l,k,r in ls:
   adj.setdefault(l,[]).append((k,r)); adj.setdefault(r,[]).append((k,l))
  for w in adj:
   v=_val(w)
   if v is None: continue
   nb=[(k,strip_pos(x).lower()) for k,x in adj[w]]
   names=[x for _,x in nb]
   rs=set()
   if any(x in PRICE for x in names) or any('$'==strip_pos(x) for _,x in nb): rs.add('price')
   if any(x in RATE for x in names): rs.add('rate')
   if any(x in REMAIN for x in names): rs.add('remain')
   if any(x in TOTAL for x in names): rs.add('whole')
   rs.add('quantity')
   roles.setdefault(round(v,6),set()).update(rs)
 return roles

def _opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 s=rec(t)
 return s or None

def learn_rules(train_links_path, train_rows_path=None):
 """从 train 每题的最终表达式与其 links，学 (left_role,right_role,op) 计数。
 这里简化为按表达式内部节点的左右叶子角色。"""
 qmap={}
 for l in open(train_links_path):
  d=json.loads(l); qmap[d['question']]=d
 # 读 train 答案的最终表达式
 ans={}
 if train_rows_path:
  for l in open(train_rows_path):
   d=json.loads(l); ms=re.findall(r'<<([^>]+)=[^>]+>>',d['answer'])
   if ms: ans[d['question']]=ms[-1]
 cnt=collections.Counter()
 for q,e in ans.items():
  if q not in qmap: continue
  roles=num_roles(qmap[q]['clause_links'])
  try: t=ast.parse(e,mode='eval').body
  except Exception: continue
  def leaf_roles(n):
   if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
    v=round(float(n.value),6); return roles.get(v,{'quantity'})
   if isinstance(n,ast.UnaryOp): return leaf_roles(n.operand)
   if isinstance(n,ast.BinOp):
    a=leaf_roles(n.left); b=leaf_roles(n.right)
    o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
    for ra in a:
     for rb in b: cnt[(ra,rb,o)]+=1
    return a|b
   return set()
  leaf_roles(t)
 return cnt

def rule_feats(q,e,roles,rule_prob):
 """候选表达式：每个内部节点 (left_role,right_role,op) 的规则概率和。"""
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*6
 out=[]
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   v=round(float(n.value),6); return roles.get(v,{'quantity'}), 0.0, 0
  if isinstance(n,ast.UnaryOp):
   r,s,c=rec(n.operand); return r,s,c
  if isinstance(n,ast.BinOp):
   ra,sa,ca=rec(n.left); rb,sb,cb=rec(n.right)
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   p=max([rule_prob.get((a,b,o),0.0) for a in ra for b in rb] or [0.0])
   return ra|rb, sa+sb+p, ca+cb+1
  return set(),0.0,0
 r,score,cnt=rec(t)
 return [score, score/max(1,cnt), float(cnt), float(len(r)), float(score>0), float(cnt>0)]
