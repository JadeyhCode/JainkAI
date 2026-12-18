#!/usr/bin/env python3
"""v0.16a 候选子集消融：dev 选子集，locked 只报告。"""
import itertools,json,re,sys,collections
sys.path.insert(0,'tools')
import gsm8k_bag as bag, gsm8k_ruleexec as r
from gsm8k_verifier import score
def load(p):
 out=[]
 for l in open(p):
  d=json.loads(l); m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def pick(q,vals):
 groups=collections.defaultdict(list)
 for k,v in vals.items(): groups[round(float(v),9)].append(k)
 best=max(groups.items(),key=lambda kv:len(kv[1]))
 if len(best[1])>=2: return best[0]
 return max(vals.values(),key=lambda v:score(q,v))
def evaluate(rows,rules,keys):
 ok=0
 for q,g in rows:
  vals={k:v for k,v in bag.cands(q,[],rules).items() if k in keys and v is not None}
  if not vals: continue
  v=pick(q,vals)
  if abs(float(v)-g)<1e-6: ok+=1
 return ok
def main():
 rules=r.train_rules('/mnt/models/v19/train_full.jsonl')
 dev=load('tests/data/gsm8k_dev200.jsonl'); locked=load('tests/data/gsm8k_holdout200.jsonl')
 sets=[('g',),('g','r'),('g','r','c','p'),('g','r','c','p','role'),('g','r','role'),('g','r','c','p','sem'),('g','r','sem'),('g','r','c','p','ilp'),('g','r','c','p','role','sem','ilp')]
 res=[]
 for keys in sets:
  d=evaluate(dev,rules,keys); l=evaluate(locked,rules,keys)
  res.append((d,l,keys)); print(keys,'dev',d,'locked',l,flush=True)
 best=max(res,key=lambda x:x[0]); print('BEST_ON_DEV',best)
if __name__=='__main__': main()
