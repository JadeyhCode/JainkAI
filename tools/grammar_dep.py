#!/usr/bin/env python3
"""v0.16a 类型化 frame/Datalog 原型：
句子级 quantity/role/relation，关系规则执行；不是通用 parser。"""
import ast,json,re,sys,collections
UNITS={'dollars':'money','dollar':'money','cents':'money','$':'money','eggs':'count','egg':'count','hours':'time','hour':'time','days':'time','day':'time','miles':'distance','mile':'distance','apples':'count','apple':'count','books':'count','book':'count','students':'count','student':'count','tickets':'count','ticket':'count','pens':'count','pen':'count','cookies':'count','cookie':'count','pounds':'mass','pound':'mass','liters':'volume','liter':'volume','percent':'percent','%':'percent'}
def tag(q):
 toks=re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\$|%",q); return toks
def parse(q):
 """返回 frames: quantities[{value,unit,role}] + target/relations"""
 s=q.lower(); out=[]
 for m in re.finditer(r'\$?(\d[\d,]*(?:\.\d+)?)',q):
  v=float(m.group(1).replace(',','')); a=max(0,m.start()-35); b=min(len(q),m.end()+35); ctx=q[a:b].lower()
  unit='unknown'
  for w in re.findall(r'[a-z]+',ctx):
   if w in UNITS: unit=UNITS[w]; break
  role='quantity'
  if '$' in q[max(0,m.start()-2):m.start()] or 'cost' in ctx or 'price' in ctx: role='price'
  elif 'per' in ctx or 'each' in ctx or 'speed' in ctx: role='rate'
  elif 'left' in ctx or 'remain' in ctx: role='remain'
  elif 'total' in ctx or 'altogether' in ctx: role='whole'
  elif any(w in ctx for w in ['sold','gave','used','ate','eats','spent','bought']): role='part'
  out.append({'value':v,'unit':unit,'role':role})
 target='count' if 'how many' in s else ('cost' if 'how much' in s or 'cost' in s else 'value')
 return out,target
def datalog(frames,target,q):
 """极简关系执行：facts -> rules；不是通用 Datalog 引擎。"""
 vals=[f['value'] for f in frames]; p=[f for f in frames if f['role']=='price']; whole=[f for f in frames if f['role']=='whole']; parts=[f for f in frames if f['role'] in ('part','remain')]
 s=q.lower()
 if p and target=='cost' and len(vals)>=2:
  cand=[x['value'] for x in frames if x not in p]
  if cand: return p[0]['value']*cand[0]
 if 'left' in s or 'remain' in s:
  if len(vals)>=2: return vals[0]-sum(vals[1:])
 if 'percent' in s or '%' in q:
  for i in range(len(vals)-1):
   if frames[i+1]['unit']=='percent' or frames[i+1]['role']=='quantity':
    pass
 if target=='count' and len(vals)>=2 and ('total' in s or 'together' in s): return sum(vals)
 if len(vals)>=2 and ('each' in s or 'per' in s): return vals[0]*vals[-1]
 return None
def main():
 test=sys.argv[1]; ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  frames,target=parse(d['question'])
  try: v=datalog(frames,target,d['question'])
  except Exception: v=None
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(f'{test}: {ok}/{n}')
if __name__=='__main__': main()
