#!/usr/bin/env python3
"""v0.22 教师步骤对齐：相似题 + 单位映射 + 教师表达式执行。"""
import ast,json,re,sys
sys.path.insert(0,'tools')
from gsm8k_case import toks, train_rows, ev
UNITS=r'(dollars?|cents?|miles?|hours?|minutes?|days?|weeks?|eggs?|cookies?|apples?|pounds?|kg|grams?|liters?|meters?|feet|inches?|yards?|students?|people|tickets?|books?|pens?|pencils?|dollars?|percent|%)'
def qty(q):
 out=[]
 for m in re.finditer(r'(\d[\d,]*(?:\.\d+)?)\s*'+UNITS,q.lower()):
  out.append((float(m.group(1).replace(',','')),m.group(2).rstrip('s')))
 return out
def solve(q, rows):
 qt=toks(q); qn=[x[0] for x in qty(q)] or [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 best=None
 for tq,steps in rows:
  tn=[x[0] for x in qty(tq)] or [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',tq)]
  if len(tn)!=len(qn): continue
  sim=len(qt&toks(tq))/max(1,len(qt|toks(tq)))
  if best is None or sim>best[0]: best=(sim,tq,steps,tn)
 if not best or best[0]<0.5: return None
 sim,tq,steps,tn=best
 # 按单位映射，再按顺序
 qtu=qty(q); ttu=qty(tq); mp={}
 for i,(v,u) in enumerate(ttu):
  for j,(w,uu) in enumerate(qtu):
   if u==uu and v not in mp: mp[v]=w; break
  else:
   if i < len(qn): mp[v]=qn[i]
 env={}; used=0
 for expr,want in steps:
  e=ast.parse(expr,mode='eval').body
  for node in ast.walk(e):
   if isinstance(node,ast.Constant) and isinstance(node.value,(int,float)):
    v=float(node.value)
    if any(abs(v-x)<1e-9 for x in env.values()): continue
    if v in mp: node.value=mp[v]
    elif used < len(qn): node.value=qn[used]; used+=1
  try: val=ev(ast.Expression(e),env)
  except Exception: return None
  env[f's{len(env)}']=val
 return val if steps else None
if __name__=='__main__':
 test=sys.argv[1]; rows=train_rows('/tmp/gsm8k_train_full.jsonl'); ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],rows)
  except Exception: v=None
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(test,ok,'/',n)
