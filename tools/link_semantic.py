#!/usr/bin/env python3
"""v0.16a Link Grammar 语义：constituency -> NP/VP/PP -> quantity/role/relations。"""
import json,re,sys
sys.path.insert(0,'tools')
from linkgrammar_parse import parse_clause, clauses
def sexpr(s):
 toks=re.findall(r'\(|\)|[^\s()]+',s); pos=0
 def rec():
  nonlocal pos
  if pos>=len(toks): return []
  if toks[pos]=='(':
   pos+=1; tag=toks[pos] if pos<len(toks) else ''; pos+=1; kids=[]
   while pos<len(toks) and toks[pos]!=')': kids.append(rec())
   pos+=1; return [tag]+kids
  t=toks[pos]; pos+=1; return t
 return rec()
def words(n):
 if isinstance(n,str): return [n]
 out=[]
 for x in n[1:]: out+=words(x)
 return out
NUMWORDS={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,'eleven':11,'twelve':12,'thirteen':13,'fourteen':14,'fifteen':15,'sixteen':16,'seventeen':17,'eighteen':18,'nineteen':19,'twenty':20,'thirty':30,'forty':40,'fifty':50,'sixty':60}
def nums(n):
 out=[]
 for x in words(n):
  if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',x): out.append(float(x.replace(',','')))
  elif x.split('.')[0].lower() in NUMWORDS: out.append(float(NUMWORDS[x.split('.')[0].lower()]))
 return out
def clean(n):
 return [x.split('.')[0] for x in words(n) if x not in ('(',' )') and not x.startswith('(')]
def verb(n):
 return [x.split('.')[0] for x in words(n) if re.search(r'\.v([^a-z]|$)',x)]
def extract(q):
 frames=[]
 for cl in clauses(q):
  s=parse_clause(cl)
  if not s: continue
  tree=sexpr(s)
  v=verb(tree) if tree else []
  # 收集所有 NP 数字和 PP per
  def walk(n, inpp=False):
   if isinstance(n,str): return
   tag=n[0]
   if tag=='PP':
    txt=' '.join(clean(n)); rate='per' in txt.lower() or 'each' in txt.lower()
    for num in nums(n): frames.append({'value':num,'role':'rate' if rate else 'quantity','ctx':txt,'verb':v[:1]})
    return
   if tag=='NP':
    ns=nums(n)
    if ns:
     txt=' '.join(clean(n)); role='quantity'
     if any(w in txt.lower() for w in ['$','dollar','dollars','cost','price']): role='price'
     for num in ns: frames.append({'value':num,'role':role,'ctx':txt,'verb':v[:1]})
    return
   for c in n[1:]: walk(c,inpp)
  walk(tree)
 return frames
def target(q):
 s=q.lower()
 if 'how many' in s: return 'count'
 if 'how much' in s or 'cost' in s or 'price' in s or '$' in q: return 'cost'
 return 'value'
def solve(q):
 fs=extract(q); ns=[x['value'] for x in fs]; t=target(q); s=q.lower()
 if len(ns)<2: return None
 prices=[x for x in fs if x['role']=='price']; rates=[x for x in fs if x['role']=='rate']
 if prices and ('remainder' in s or 'remain' in s or 'left' in s or 'sells' in s):
  others=[x['value'] for x in fs if x['role']!='price']
  if len(others)>=2: return (others[0]-sum(others[1:]))*prices[0]['value']
  if others: return others[0]*prices[0]['value']
 if t=='cost' and prices:
  other=[x['value'] for x in fs if x['role']!='price']
  if other: return prices[0]['value']*other[0]
 if ('left' in s or 'remain' in s) and len(ns)>=2: return ns[0]-sum(ns[1:])
 if ('per' in s or 'each' in s) and rates:
  others=[x['value'] for x in fs if x['role']!='rate']
  if others: return rates[0]['value']*others[0]
 if ('total' in s or 'together' in s) and len(ns)>=2: return sum(ns)
 return None
if __name__=='__main__':
 for p in sys.argv[1:]:
  ok=0;n=0
  for l in open(p):
   d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
   try: v=solve(d['question'])
   except Exception: v=None
   if v is not None and abs(float(v)-g)<1e-6: ok+=1
  print(p,ok,'/',n)
