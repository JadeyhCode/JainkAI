#!/usr/bin/env python3
"""v0.16a locked 成功/失败分布分析（只用于诊断，不用于调参）。"""
import json,re,sys
sys.path.insert(0,'tools')
import expr_dp as dp
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def feats(q,g,ns):
 s=q.lower()
 return {'nnum':len(ns),'gold':g,'int':g==int(g),'big':abs(g)>1000,'frac':g<0,
         'total':any(w in s for w in ['total','altogether','together']),
         'left':any(w in s for w in ['left','remain']),
         'per':any(w in s for w in ['per','each']),
         'pct':'%' in q or 'percent' in s,
         'dollar':'$' in q or 'dollar' in s,
         'times':'times' in s or 'twice' in s or 'half' in s,
         'qlen':len(q)}
rows=load('tests/data/gsm8k_holdout200.jsonl')
oracle=[];miss=[]
for q,g in rows:
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 (oracle if any(abs(v-g)<1e-6 for v in allv) else miss).append(feats(q,g,ns))
def avg(xs,k): return round(sum(x[k] for x in xs)/max(1,len(xs)),2)
for k in ['nnum','int','big','frac','total','left','per','pct','dollar','times','qlen']:
 print(k,'oracle',avg(oracle,k),'miss',avg(miss,k))
print('counts oracle',len(oracle),'miss',len(miss))
