#!/usr/bin/env python3
"""v0.26 procedure 检索/执行：从 44 条正确轨迹找相似题，映射数字并逐步执行。"""
import ast,json,re,sys
sys.path.insert(0,'tools')
from gsm8k_case import toks
OPS={ast.Add:lambda a,b:a+b,ast.Sub:lambda a,b:a-b,ast.Mult:lambda a,b:a*b,ast.Div:lambda a,b:a/b}
def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def ev(e,env):
 if isinstance(e,ast.Expression): return ev(e.body,env)
 if isinstance(e,ast.Constant) and isinstance(e.value,(int,float)): return e.value
 if isinstance(e,ast.BinOp) and type(e.op) in OPS: return OPS[type(e.op)](ev(e.left,env),ev(e.right,env))
 if isinstance(e,ast.UnaryOp) and isinstance(e.op,ast.USub): return -ev(e.operand,env)
 raise ValueError
def load(p):
 out=[]
 for l in open(p):
  d=json.loads(l); out.append((d['q'],d['steps'],nums(d['q'])))
 return out
def solve(q, rows, min_sim=0.55):
 qt=toks(q); qn=nums(q)
 if not qn: return None
 best=None
 for tq,steps,tn in rows:
  if len(tn)!=len(qn): continue
  sim=len(qt&toks(tq))/max(1,len(qt|toks(tq)))
  if best is None or sim>best[0]: best=(sim,steps,tn)
 if not best or best[0]<min_sim: return None
 sim,steps,tn=best
 mp={id(v):qn[i] for i,v in enumerate(tn)}
 env={}
 for st in steps:
  e=ast.parse(st['expr'],mode='eval').body
  for node in ast.walk(e):
   if isinstance(node,ast.Constant) and isinstance(node.value,(int,float)):
    v=float(node.value)
    if any(abs(v-x)<1e-9 for x in env.values()): continue
    if v in mp: node.value=mp[v]
  try: val=ev(ast.Expression(e),env)
  except Exception: return None
  env[f's{len(env)}']=val
 return val if steps else None
def main():
 test=sys.argv[1]; rows=load('/mnt/models/v19/distilled_dev200.jsonl'); ok=0;oracle=0
 for l in open(test):
  d=json.loads(l); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],rows)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(f'{test}: {ok}/200')
if __name__=='__main__': main()
