#!/usr/bin/env python3
"""v0.16a 特征集9：feats2 + usage 集合特征（候选叶子是否落在 usage 模型预测的
“最终会用到的题干数字”集合里）。usage 模型只从 train worked traces 学，纯题干特征。"""
import ast,sys,numpy as np
sys.path.insert(0,'tools')
import expr_feats2 as f2, expr_usage as ug

def _leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

class UsageSet:
 def __init__(self,train='/mnt/models/v16a/train6000_clean.jsonl'):
  m,sc=ug.train(train); self.um=ug.UsageModel(m,sc); self._cache={}
 def feats(self,q,e,ns):
  if q in self._cache: P=self._cache[q]
  else:
   ns2,P=self.um.probs(q); self._cache[q]=P
  if len(P)==0 or len(ns)==0: return [0.0]*8
  order=np.argsort(-P)
  for k in (1,2,3):
   top=set(order[:k].tolist())
   lv=_leaves(e); used=set()
   for x in lv:
    for i,y in enumerate(ns):
     if abs(x-y)<1e-9: used.add(i); break
   # 只保留前三个 k 的结果
  out=[]
  lv=_leaves(e); used=set()
  for x in lv:
   for i,y in enumerate(ns):
    if abs(x-y)<1e-9: used.add(i); break
  for k in (1,2,3,4):
   top=set(order[:min(k,len(order))].tolist())
   out += [float(used<=top), float(len(used & top))/max(1,len(used)),
           float(len(used - top))]
  # 预测使用概率的总和差
  out += [float(sum(P[i] for i in used)-sum(P))]
  return out
