#!/usr/bin/env python3
"""v0.16a 类型化依存 frame：token -> quantity(unit,role) -> relation。
这是符号 parser 的研究原型，不是完整 CCG。"""
import re
UNITS=['dollars','dollar','cents','cent','eggs','egg','cookies','cookie','hours','hour','minutes','minute','days','day','weeks','week','miles','mile','meters','feet','pounds','pound','kg','liters','liter','apples','apple','students','student','people','tickets','ticket','books','book','pens','pen','pencils','pencil','percent']
VERB_ROLE={
 'cost':'price','costs':'price','paid':'price','pay':'price','pays':'price','price':'price',
 'sold':'part','sells':'part','buy':'part','buys':'part','bought':'part','eats':'part','ate':'part','gave':'part','gives':'part','used':'part','uses':'part','spent':'part',
 'left':'remain','remain':'remain','remains':'remain',
}
def verbs():
 return VERB_ROLE
def tokenize(q): return re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\$|%",q)
def quantities(q):
 toks=tokenize(q); out=[]
 for i,t in enumerate(toks):
  if not re.fullmatch(r'\d[\d,]*(?:\.\d+)?',t): continue
  v=float(t.replace(',','')); win=toks[max(0,i-5):i+6]; low=[x.lower() for x in win]
  unit='unknown'
  for w in low:
   if w in UNITS: unit=w.rstrip('s'); break
  role='quantity'
  for w in low:
   if w in VERB_ROLE: role=VERB_ROLE[w]; break
  if 'per' in low or 'each' in low: role='rate'
  elif 'total' in low or 'altogether' in low: role='whole'
  elif '%' in win or 'percent' in low: role='percent'
  if '%' in win or (i+1<len(toks) and toks[i+1]=='%'): role='percent'
  if '$' in win: role='price'
  out.append({'value':v,'unit':unit,'role':role,'pos':i})
 return out
def relations(q,qs):
 rel=[]
 if 'per' in q.lower() or 'each' in q.lower(): rel.append(('rate',))
 if 'left' in q.lower() or 'remain' in q.lower(): rel.append(('remain',))
 if 'total' in q.lower() or 'altogether' in q.lower() or 'together' in q.lower(): rel.append(('total',))
 if '%' in q or 'percent' in q.lower() or 'discount' in q.lower(): rel.append(('percent',))
 return rel
def target(q):
 s=q.lower()
 if 'how many' in s: return 'count'
 if 'how much' in s or 'cost' in s or 'price' in s or '$' in q: return 'cost'
 return 'value'
