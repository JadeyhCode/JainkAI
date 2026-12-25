#!/usr/bin/env python3
"""v0.16a 特征集6：feats4 + 数字位置使用位 + 数字序列保序 + 算子/叶数结构。"""
import ast,sys
sys.path.insert(0,'tools')
import expr_feats4 as f4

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

def feats6(q,v,e,n):
 base=f4.feats4(q,v,e,n)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return base+[0.0]*12
 lv=_leaves(t); ops=_ops(t)
 ns=list(n) if n else []
 used=[float(any(abs(x-y)<1e-9 for x in lv)) for y in ns[:6]]
 used+= [0.0]*(6-len(used))
 # 叶值在题干中的位置序列是否非降
 pos=[]
 for x in lv:
  idx=[i for i,y in enumerate(ns) if abs(y-x)<1e-9]
  pos.append(idx[0] if idx else -1)
 order=1.0 if pos and all(p>=0 for p in pos) and all(pos[i]<=pos[i+1] for i in range(len(pos)-1)) else 0.0
 rev=1.0 if pos and all(p>=0 for p in pos) and all(pos[i]>=pos[i+1] for i in range(len(pos)-1)) else 0.0
 return base+used+[
  order, rev, float(len(set(round(x,6) for x in lv))),
  float(len(lv)-1), float(len(ops)),
  float(len(ns)<=2), float(len(ns)==3), float(len(ns)>=4),
 ]
