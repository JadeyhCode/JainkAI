#!/usr/bin/env python3
"""v0.20 步骤类比执行器：检索相似训练题，把其步骤数字映射到新题，逐步执行。
训练用 train 的 <<expr=result>>；测试不读答案。"""
import argparse, ast, json, re, sys
STOP=set("a an the of to in on for and or is are was were be with at by from as that this it its he she they his her their how many much what which percent".split())
OPS={ast.Add:lambda a,b:a+b,ast.Sub:lambda a,b:a-b,ast.Mult:lambda a,b:a*b,ast.Div:lambda a,b:a/b}
def toks(q): return {w for w in re.findall(r"[a-z]+",q.lower()) if w not in STOP and len(w)>1}
def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def ev(e, env):
 if isinstance(e,ast.Expression): return ev(e.body,env)
 if isinstance(e,ast.Constant) and isinstance(e.value,(int,float)): return e.value
 if isinstance(e,ast.Name):
  if e.id in env: return env[e.id]
  raise ValueError(e.id)
 if isinstance(e,ast.BinOp) and type(e.op) in OPS: return OPS[type(e.op)](ev(e.left,env),ev(e.right,env))
 if isinstance(e,ast.UnaryOp) and isinstance(e.op,ast.USub): return -ev(e.operand,env)
 raise ValueError
def train_rows(p):
 out=[]
 for l in open(p,encoding='utf-8'):
  try: d=json.loads(l)
  except: continue
  exprs=[]
  for m in re.finditer(r"<<([^>]+)=([^>]+)>>",d['answer']):
   try: val=float(m.group(2).replace(',','').replace('$',''))
   except: continue
   exprs.append((m.group(1),val))
  if exprs: out.append((d['question'],exprs))
 return out
def solve(q, rows):
 qt=toks(q); qn=nums(q); best=None
 for tq,steps in rows:
  if len(nums(tq))!=len(qn) or not qn: continue
  tt=toks(tq); inter=len(qt&tt); sim=inter/max(1,len(qt|tt))
  if best is None or sim>best[0]: best=(sim,tq,steps)
 if not best or best[0]<0.55: return None
 sim,tq,steps=best
 oldn=nums(tq)
 # map old numbers to new by order of first appearance
 mp={}
 for o,n in zip(oldn,qn): mp.setdefault(o,n)
 env={}
 for expr,want in steps:
  e=ast.parse(expr,mode='eval').body
  # replace numeric constants by mapping, and previous results by env names? use direct result substitution
  for node in ast.walk(e):
   if isinstance(node,ast.Constant) and isinstance(node.value,(int,float)):
    v=float(node.value)
    if v in mp: node.value=mp[v]
  try: val=ev(ast.Expression(e),env)
  except Exception: return None
  env[str(len(env))]=val
 return val if steps else None
def main():
 ap=argparse.ArgumentParser(); ap.add_argument("test"); ap.add_argument("--train",default="/tmp/gsm8k_train_full.jsonl")
 a=ap.parse_args(); rows=train_rows(a.train); ok=0; n=0
 for l in open(a.test,encoding='utf-8'):
  d=json.loads(l); n+=1
  g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: got=solve(d['question'],rows)
  except Exception: got=None
  if got is not None and abs(float(got)-g)<1e-6: ok+=1
 print(f"{a.test}: {ok}/{n}")
if __name__=='__main__': main()
