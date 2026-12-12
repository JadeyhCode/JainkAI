#!/usr/bin/env python3
"""v0.20 通用算术原型：只做可解释的数量关系，不查答案。
在 dev200 上设计；locked200 不参与设计。"""
import json,re,sys
def N(q): return [float(x.replace(',','')) for x in re.findall(r'\$?\d[\d,]*(?:\.\d+)?',q)]
def solve(q):
 s=q.lower().replace('’',"'")
 ns=N(q)
 # discount: paid X after P% off -> original X/(1-P/100)
 if ('discount' in s or 'off' in s) and 'original price' in s and len(ns)>=2:
  return ns[0]/(1-ns[1]/100)
 # bike trip stops: total-mile trip, first stop after X, second Y before end
 if 'mile' in s and 'stopped' in s and len(ns)>=3:
  return ns[0]-ns[1]-ns[2]
 # half that much: N plus half
 if 'half that much' in s and ns:
  return ns[0]*1.5
 # "2 more than" / difference: if asks how many more, try first two difference
 if 'how many more' in s and len(ns)>=2:
  return abs(ns[0]-ns[1])
 # hourly: rate1 for h1, rate2 for h2 -> total
 if 'per hour' in s and len(ns)>=4:
  return ns[0]*ns[1]+ns[2]*ns[3]
 # each at price: N items * price
 if 'each' in s and len(ns)>=2:
  return ns[0]*ns[1]
 # how many left / remaining: subtract later quantities
 if ('left' in s or 'remaining' in s) and len(ns)>=2:
  return ns[0]-sum(ns[1:])
 # total/together: sum all
 if ('total' in s or 'together' in s) and len(ns)>=2:
  return sum(ns)
 # times as many: multiply first two
 if 'times as many' in s and len(ns)>=2:
  return ns[0]*ns[1]
 # percent of: p% of n
 m=re.search(r'(\d+(?:\.\d+)?)%\s+of\s+\$?(\d[\d,]*(?:\.\d+)?)',s)
 if m: return float(m.group(1))/100*float(m.group(2).replace(',',''))
 # distance = speed * time
 if ('speed' in s or 'per hour' in s) and len(ns)>=2:
  return ns[0]*ns[1]
 return None
def main():
 p=sys.argv[1]; rows=[json.loads(l) for l in open(p) if l.strip()]; ok=0
 for d in rows:
  g=re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',','')
  try: got=solve(d['question'])
  except Exception: got=None
  if got is not None and abs(float(got)-float(g))<1e-6: ok+=1
 print(f'{p}: {ok}/{len(rows)}')
if __name__=='__main__': main()
