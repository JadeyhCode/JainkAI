#!/usr/bin/env python3
"""v0.20 步骤级 verifier：不读答案，按题干约束给候选答案打分。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
import gsm8k_case_pos as cp
def score(q,v):
 if v is None: return -1e9
 s=q.lower(); ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 x=float(v); sc=0.0
 if abs(x-round(x))<1e-9: sc+=2
 if x>=0: sc+=1
 if 'how many' in s: sc+=2 if abs(x-round(x))<1e-9 else -1
 if 'percent' in s or '%' in s:
  sc+=2 if 0<=x<=100 else -2
 if ('left' in s or 'remain' in s) and ns:
  sc+=1 if x<=max(ns)+1e-9 else -1
 if 'more than' in s or 'difference' in s:
  sc+=1 if x>=0 else -1
 if 'total' in s and ns:
  sc+=1 if x>=max(ns) else 0
 # 候选在题干数字中，可能是中间量，降权
 if any(abs(x-n)<1e-9 for n in ns): sc-=0.5
 return sc
def pick(q,rows,rules):
 vals={'g':g.solve(q),'r':r.solve(q,rules),'c':c.solve(q,rows),'p':cp.solve(q,rows)}
 best=None
 for k,v in vals.items():
  sc=score(q,v)
  if best is None or sc>best[0]: best=(sc,k,v)
 return best[1],best[2]
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train); ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: k,v=pick(d['question'],rows,rules)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(f'{a.test}: {ok}/{n}')
if __name__=='__main__': main()
