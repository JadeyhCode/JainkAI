#!/usr/bin/env python3
"""v0.16a 特征集4：在 feats2 基础上加“数字使用方式/结果与题干数字关系”特征。
纯符号；只用题干与表达式。"""
import ast,math,sys
sys.path.insert(0,'tools')
import expr_feats2 as f2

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

def _leaves(n):
 if isinstance(n,ast.Constant): return [float(n.value)]
 if isinstance(n,ast.UnaryOp): return _leaves(n.operand)
 if isinstance(n,ast.BinOp): return _leaves(n.left)+_leaves(n.right)
 return []

def _ops(n):
 if isinstance(n,ast.BinOp):
  o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
  return _ops(n.left)+_ops(n.right)+[o]
 return []

def _inter(n,acc):
 if isinstance(n,ast.BinOp):
  _inter(n.left,acc); _inter(n.right,acc); acc.append(_evaln(n))
 return acc

def feats4(q,v,e,n):
 base=f2.feats2(q,v,e,n)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return base+[0.0]*14
 lv=_leaves(t); ops=_ops(t); acc=[x for x in _inter(t,[]) if x==x]
 ns=list(n) if n else []
 maxn=max(ns) if ns else 0; minn=min(ns) if ns else 0
 used=set(round(x,6) for x in lv)
 qn=set(round(x,6) for x in ns)
 hit=used & qn
 distinct=len(hit)
 frac=distinct/max(1,len(qn))
 allq=float(qn and hit==qn)
 firstq=float(bool(qn) and any(abs(x-ns[0])<1e-9 for x in lv)) if ns else 0.0
 lastq=float(bool(qn) and any(abs(x-ns[-1])<1e-9 for x in lv)) if ns else 0.0
 return base+[
  float(distinct), frac, allq, firstq, lastq,
  float(v>maxn), float(v<minn), float(minn<=v<=maxn),
  float(abs(v-sum(ns))<1e-6) if ns else 0.0,
  float(abs(v-100.0)<1e-6),
  float(len(set(ops))), float(len(ops))-float(len(lv)-1),
  float(all(x>=0 for x in acc)) if acc else 0.0,
  float(len(acc) and max(acc)<=1e6),
 ]
