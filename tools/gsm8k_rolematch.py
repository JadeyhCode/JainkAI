#!/usr/bin/env python3
"""v0.27 procedure 角色/单位匹配：按单位签名/目标/算子序列检索，不按题干 Jaccard。"""
import ast,json,re,sys,collections
sys.path.insert(0,'tools')
from gsm8k_case import toks
OPS={ast.Add:lambda a,b:a+b,ast.Sub:lambda a,b:a-b,ast.Mult:lambda a,b:a*b,ast.Div:lambda a,b:a/b}
UNITS=['dollars','dollar','cents','price','eggs','cookies','hours','hour','minutes','days','weeks','miles','meters','feet','pounds','kg','liters','apples','students','people','tickets','books','pens','pencils','percent']
def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def units(q):
 s=q.lower(); out=[]
 for u in UNITS:
  if u in s: out.append(u[:-1] if u.endswith('s') else u)
 return out
def target(q):
 s=q.lower()
 if '$' in q or 'cost' in s or 'how much' in s: return 'cost'
 if 'percent' in s or '%' in s: return 'percent'
 if 'how many' in s: return 'count'
 return 'number'
def sig(q,steps):
 ops=[]
 for st in steps:
  for o in '*/+-':
   if o in st['expr']: ops.append(o); break
 return (target(q),tuple(units(q)),len(nums(q)),tuple(ops))
def ev(e,env):
 if isinstance(e,ast.Expression): return ev(e.body,env)
 if isinstance(e,ast.Constant) and isinstance(e.value,(int,float)): return e.value
 if isinstance(e,ast.BinOp) and type(e.op) in OPS: return OPS[type(e.op)](ev(e.left,env),ev(e.right,env))
 if isinstance(e,ast.UnaryOp) and isinstance(e.op,ast.USub): return -ev(e.operand,env)
 raise ValueError
def load(p):
 out=[]
 for l in open(p):
  d=json.loads(l); out.append((d['q'],d['steps'],sig(d['q'],d['steps']),nums(d['q'])))
 return out
def solve(q, rows, scored=False):
 qn=nums(q); qs=sig(q,[]); qt=target(q); qu=set(units(q))
 best=None
 for tq,steps,s,tn in rows:
  if len(tn)!=len(qn): continue
  score=2*len(qu&set(s[1])) + (1 if s[0]==qt else 0) + (1 if s[3]==qs[3] else 0)
  if best is None or score>best[0]: best=(score,steps,s,tn)
 if not best or best[0]<=0:
  return (None,0) if scored else None
 score,steps,s,tn=best
 if len(tn)!=len(qn): return (None,0) if scored else None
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
  except Exception: return (None,0) if scored else None
  env[f's{len(env)}']=val
 return (val,score) if scored else val
def main():
 test=sys.argv[1]; rows=load('/mnt/models/v19/procedure_train6k.jsonl'); ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],rows)
  except Exception: v=None
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(test,ok,'/',n)
if __name__=='__main__': main()
