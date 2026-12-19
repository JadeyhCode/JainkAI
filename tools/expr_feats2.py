#!/usr/bin/env python3
"""v0.16a 扩展表达式特征：在 expr_rerank.feats 基础上加中间量/叶序/结构特征。
只用题干与表达式，不看答案；训练/选择集不碰 locked。"""
import ast,math,re,sys
sys.path.insert(0,'tools')
import expr_rerank as er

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
  _inter(n.left,acc); _inter(n.right,acc)
  acc.append(_evaln(n))
 return acc

def _depth(n):
 if isinstance(n,ast.Constant): return 0
 if isinstance(n,ast.UnaryOp): return _depth(n.operand)+1
 if isinstance(n,ast.BinOp): return max(_depth(n.left),_depth(n.right))+1
 return 0

def feats2(q,v,e,n):
 base=er.feats(q,v,e,n)
 try:
  t=ast.parse(e,mode='eval').body
 except Exception:
  return base+[0.0]*16
 lv=_leaves(t); ops=_ops(t); acc=_inter(t,[])
 acc=[x for x in acc if x==x]
 nint=sum(1 for x in acc if abs(x-round(x))<1e-9)
 nneg=sum(1 for x in acc if x<0)
 maxacc=max((abs(x) for x in acc),default=0)
 # 叶序：叶值在题干数字序列中的位置是否单调不减
 pos=[]
 for x in lv:
  idx=[i for i,y in enumerate(n) if abs(y-x)<1e-9]
  pos.append(idx[0] if idx else -1)
 mono=0.0
 if all(p>=0 for p in pos): mono=1.0 if all(pos[i]<=pos[i+1] for i in range(len(pos)-1)) else 0.0
 maxn=max(n) if n else 0
 return base+[
  len(acc), float(len(lv)), nint/max(1,len(acc)), float(nint==len(acc) and len(acc)>0),
  float(nneg>0), math.log1p(maxacc), math.log1p(abs(v)),
  mono, float(any(abs(v-x)<1e-9 for x in n)),
  float(any(abs(x-(maxn))<1e-9 for x in lv)),
  float(any(abs(x-(n[0]))<1e-9 for x in lv)) if n else 0.0,
  float(_depth(t)), float(ops[-1]=='+') if ops else 0.0,
  float(ops[-1]=='-') if ops else 0.0,
  float(ops[-1]=='*') if ops else 0.0,
  float(ops[-1]=='/') if ops else 0.0,
 ]
