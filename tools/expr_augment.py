#!/usr/bin/env python3
"""v0.16a 训练数据增广（只用 train worked traces）：
把训练题题干里的数字随机替换成新数字，同时把最终表达式里的叶子按位置映射到新数字，
重算 gold。这样得到更多“数字不同、结构相同”的训练样本，教 rerank 泛化数值模式。
不碰 locked。"""
import ast,json,re,sys,random

def last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def qnums(q):
 return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def replace_question_numbers(q,new_nums):
 it=iter(new_nums)
 def sub(m):
  try: return str(next(it))
  except StopIteration: return m.group(0)
 return re.sub(r'\d[\d,]*(?:\.\d+)?',sub,q)

def eval_expr(e,mapping):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   v=round(float(n.value),6)
   return ast.Constant(value=mapping.get(v,n.value))
  if isinstance(n,ast.UnaryOp):
   n.operand=rec(n.operand); return n
  if isinstance(n,ast.BinOp):
   n.left=rec(n.left); n.right=rec(n.right); return n
  return n
 t=rec(t)
 try: return float(eval(ast.unparse(t),{'__builtins__':{}},{}))
 except Exception: return None

def augment(rows,times=1,seed=1,max_num=60):
 """rows: [(question, gold, expr)] -> [(new_q,new_gold)]"""
 rng=random.Random(seed); out=[]
 for q,g,e in rows:
  if not e: continue
  ns=qnums(q)
  if not ns: continue
  for _ in range(times):
   new=[rng.randint(1,max_num) for _ in ns]
   m={round(a,6):float(b) for a,b in zip(ns,new)}
   ng=eval_expr(e,m)
   if ng is None or abs(ng)>1e9: continue
   nq=replace_question_numbers(q,new)
   out.append((nq,ng))
 return out
