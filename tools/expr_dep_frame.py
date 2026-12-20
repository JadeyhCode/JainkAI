#!/usr/bin/env python3
"""v0.16a 依存 frame 特征：用 link-grammar 链接把题干数字绑到“动词/单位”上，
构造每个数字的 typed role（price/rate/remain/whole/quantity）与它的链接标签集合，
作为候选表达式的结构特征（节点左右角色的规则命中）。

与 expr_ilp_roles 的区别：这里直接用 link label 本身的类型（AN/NM/Op/Jp 等）
和数字所在链接的标签，而不是粗角色。
纯符号；train/dev/locked links 缓存已有。"""
import json,re,sys,collections
sys.path.insert(0,'tools')
from link_dep import strip_pos

def _num(w):
 b=strip_pos(w).strip('’')
 return re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b)

def link_types(clause_links):
 """数字 -> set(link label)（与数字直接相连的链接标签）。"""
 out={}
 for ls in clause_links:
  for a,k,b in ls:
   for x in (a,b):
    if _num(x):
     v=round(float(strip_pos(x).replace(',','')),6)
     out.setdefault(v,set()).add(k)
 return out

def label_feats(q,e,ns,lt):
 """候选表达式叶子对应的 link 标签类型是否支持该叶子所在运算符。"""
 import ast
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*8
 def leaf_labels(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   return lt.get(round(float(n.value),6),set())
  if isinstance(n,ast.UnaryOp): return leaf_labels(n.operand)
  if isinstance(n,ast.BinOp): return leaf_labels(n.left)|leaf_labels(n.right)
  return set()
 def rec(n):
  if isinstance(n,ast.Constant): return leaf_labels(n),0,0.0
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp):
   la,_,sa=rec(n.left); lb,_,sb=rec(n.right)
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   # 运算符与标签的支持度：乘法偏好 AN/NM/ND/Op（单位/数量/宾语），加法偏好 Mp/Jp/Dmcn
   pref={'*':{'AN','NM','NMnx','ND','Op','Opn','Opt'},'+':{'Mp','Jp','Dmcn','Mf'},
         '-':{'Mp','Jp','Rn','NMnx'},'/':{'Mp','Jp','ND','NMnx'}}[o]
   hit=len((la|lb)&pref)/max(1,len(la|lb))
   return la|lb,0,sa+sb+hit
  return set(),0,0.0
 labels,_,score=rec(t)
 return [score, float(len(labels)), float('AN' in labels), float('Mp' in labels),
         float('Jp' in labels), float('ND' in labels), float('Op' in labels), float('NMnx' in labels)]
