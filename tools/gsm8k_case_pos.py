#!/usr/bin/env python3
"""v0.20 步骤类比 v2：按数字出现位置映射，不按数值相等。"""
import ast,json,re,sys
sys.path.insert(0,'tools')
from gsm8k_case import toks, nums, train_rows, ev
def solve(q, rows):
 qt=toks(q); qn=nums(q); best=None
 for tq,steps in rows:
  tn=nums(tq)
  if len(tn)!=len(qn) or not qn: continue
  sim=len(qt&toks(tq))/max(1,len(qt|toks(tq)))
  if best is None or sim>best[0]: best=(sim,tq,steps,tn)
 if not best or best[0]<0.55: return None
 sim,tq,steps,tn=best; qn=nums(q)
 # 位置映射：训练第 i 个数字 -> 测试第 i 个
 mp={id:qn[i] for i in range(len(tn))}
 used=0; env={}; const_pos={}
 # 预扫描：表达式常量按出现顺序对应训练数字
 pos=0
 for expr,want in steps:
  e=ast.parse(expr,mode='eval').body
  for node in ast.walk(e):
   if isinstance(node,ast.Constant) and isinstance(node.value,(int,float)):
    v=float(node.value)
    # 若常量等于前一步结果，保留；否则按出现位置映射
    if any(abs(v-x)<1e-9 for x in env.values()):
     continue
    # 找训练数字中第 pos 个
    if pos < len(tn):
     node.value=qn[pos]; pos+=1
  try: val=ev(ast.Expression(e),env)
  except Exception: return None
  env[f's{len(env)}']=val
 return val if steps else None
if __name__=='__main__':
 test=sys.argv[1]; rows=train_rows('/tmp/gsm8k_train_full.jsonl'); ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],rows)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(test,ok,'/',n)
