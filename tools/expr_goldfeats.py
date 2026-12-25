#!/usr/bin/env python3
"""v0.16a 答案量级先验：从 train worked traces 学 P(答案量级/整数性/与题干数字关系 | 题干)。
只用题干；候选答案的值作为特征。纯符号（HistGB 树模型）。"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')

def _last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def _val(e):
 try: return float(eval(e,{'__builtins__':{}},{}))
 except Exception: return None

def qfeats(q):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 low=q.lower()
 f=[len(ns), max(ns) if ns else 0, min(ns) if ns else 0, sum(ns), float(sum(ns)>0)]
 f+=[1.0 if c in low else 0.0 for c in ['half','twice','double','third','quarter','dozen','pair','week','hour','minute','month','year','percent','%','per','each','total','left','remain','altogether','together','times','share','split','more than','less than','cost','price','sold','bought','paid','spent','earned','gave']]
 return f

def train(path='/mnt/models/v16a/train6000_clean.jsonl'):
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  e=_last_expr(d['answer'])
  if not e: continue
  v=_val(e)
  if v is None: continue
  q=d['question']; ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  if not ns: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if not m: continue
  g=float(m.group(1).replace(',',''))
  f=qfeats(q)+[v, abs(v), float(v==int(v)), float(v>=0), np.log1p(abs(v)),
                float(any(abs(v-x)<1e-9 for x in ns)), v/max(1,max(ns)) if ns else 0,
                float(v>max(ns)), float(v<min(ns))]
  X.append(f); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)
