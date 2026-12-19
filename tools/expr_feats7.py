#!/usr/bin/env python3
"""v0.16a 特征集7：feats2 + 隐式常量特征（表达式里出现、但题干数字里没有的常量，
是否来自题干 cue 的常见常量）+ 单位特征。"""
import ast,re,sys
sys.path.insert(0,'tools')
import expr_feats2 as f2, expr_units as eu

CUE_CONST={'half':{2.0,0.5},'twice':{2.0},'double':{2.0},'third':{3.0,1/3},'quarter':{4.0,0.25},
 'dozen':{12.0},'pair':{2.0},'week':{7.0},'hour':{60.0},'minute':{60.0},'year':{12.0},
 'day':{24.0},'percent':{100.0,0.01},'%':{100.0,0.01}}

def _leaves(n):
 if isinstance(n,ast.Constant): return [float(n.value)]
 if isinstance(n,ast.UnaryOp): return _leaves(n.operand)
 if isinstance(n,ast.BinOp): return _leaves(n.left)+_leaves(n.right)
 return []

def cue_consts(q):
 s=q.lower(); out=set()
 for c,vals in CUE_CONST.items():
  if c=='%':
   if '%' in q: out|=vals
  elif re.search(r'\b'+re.escape(c)+r'\b',s): out|=vals
 return out

def feats7(q,v,e,n):
 base=f2.feats2(q,v,e,n)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return base+eu.unit_feats(q,e)+[0.0]*6
 lv=_leaves(t)
 qn=[round(x,6) for x in n]
 imp=[x for x in lv if not any(abs(x-y)<1e-9 for y in n)]
 allowed=cue_consts(q)
 imp_ok=all(any(abs(x-y)<1e-9 for y in allowed) for x in imp) if imp else False
 return base+eu.unit_feats(q,e)+[
  float(len(imp)), float(len(imp)>0), float(imp_ok),
  float(len(imp)>0 and imp_ok), float(len(allowed)>0),
  float(len(imp)>0 and len(allowed)>0 and imp_ok),
 ]
