#!/usr/bin/env python3
"""v0.16a 候选池硬过滤器集合（纯符号，只用题干与表达式，不查答案）。
供 rerank 实验选择池；每种过滤器在 dev200/val 上测 oracle 与池大小。"""
import ast,re,sys
sys.path.insert(0,'tools')
import expr_units as eu

def _evaln(n):
 if isinstance(n,ast.Constant): return float(n.value)
 if isinstance(n,ast.UnaryOp): return -_evaln(n.operand)
 if isinstance(n,ast.BinOp):
  a,b=_evaln(n.left),_evaln(n.right)
  if isinstance(n.op,ast.Add): return a+b
  if isinstance(n.op,ast.Sub): return a-b
  if isinstance(n.op,ast.Mult): return a*b
  if isinstance(n.op,ast.Div): return a/b if b else float('nan')
 return float('nan')

def _inter(n,acc):
 if isinstance(n,ast.BinOp):
  _inter(n.left,acc); _inter(n.right,acc)
  try: acc.append(_evaln(n))
  except Exception: pass
 return acc

def int_inter(e):
 """所有中间结果为整数。"""
 try: acc=_inter(ast.parse(e,mode='eval').body,[])
 except Exception: return False
 return bool(acc) and all(x==int(x) for x in acc)

def nonneg_int_inter(e):
 try: acc=_inter(ast.parse(e,mode='eval').body,[])
 except Exception: return False
 return bool(acc) and all(x==int(x) and x>=0 for x in acc)

def no_unit_violation(q,e):
 try: return eu.unit_feats(q,e)[0]==0
 except Exception: return True

def depth(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return 0
 def rec(n):
  if isinstance(n,ast.Constant): return 0
  if isinstance(n,ast.UnaryOp): return rec(n.operand)+1
  if isinstance(n,ast.BinOp): return max(rec(n.left),rec(n.right))+1
  return 0
 return rec(t)

def nops(e):
 return sum(e.count(o) for o in '+-*/')

FILTERS={
 'all': lambda q,e: True,
 'int': lambda q,e: int_inter(e),
 'nonneg_int': lambda q,e: nonneg_int_inter(e),
 'unit0': lambda q,e: no_unit_violation(q,e),
 'depth<=2': lambda q,e: depth(e)<=2,
 'ops<=2': lambda q,e: nops(e)<=2,
 'ops>=1': lambda q,e: nops(e)>=1,
 'ops1_only': lambda q,e: nops(e)==1,
 'int_or_unit0': lambda q,e: int_inter(e) or no_unit_violation(q,e),
}
