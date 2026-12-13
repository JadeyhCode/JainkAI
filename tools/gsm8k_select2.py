#!/usr/bin/env python3
"""v0.20 一致性选择器：多候选同值优先，否则 verifier。"""
import argparse,json,re,sys,collections
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r, gsm8k_case_pos as cp
import gsm8k_bag as bag
import gsm8k_manual as manual
from gsm8k_verifier import score
def cands(q,rows,rules):
 d=bag.cands(q,rows,rules)
 return {k:v for k,v in d.items() if v is not None}
def pick(q,rows,rules):
 try: mv=manual.solve(q)
 except Exception: mv=None
 if mv is not None: return mv
 d=cands(q,rows,rules)
 if not d: return None
 # 同值分组；只信任 g/r/c/p 的共识
 groups=collections.defaultdict(list)
 for k,v in d.items(): groups[round(float(v),9)].append(k)
 best=max(groups.items(),key=lambda kv:len(kv[1]))
 if len(best[1])>=2: return best[0]
 return max(d.values(),key=lambda v:score(q,v))
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train); ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=pick(d['question'],rows,rules)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(a.test,ok,'/',n)
if __name__=='__main__': main()
