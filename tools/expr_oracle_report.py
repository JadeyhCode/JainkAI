#!/usr/bin/env python3
"""v0.16a locked 200 oracle 与候选池大小报告（只读，不训练）。"""
import argparse,json,re,sys,statistics
sys.path.insert(0,'tools')
import expr_dp as dp

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 a=ap.parse_args()
 rows=[json.loads(l) for l in open(a.test)]
 hit=0;n=0;pools=[]
 for r in rows:
  q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; pools.append(len(allv))
  hit+=any(abs(v-g)<1e-6 for v in allv)
 print(json.dumps({'n':n,'oracle':hit,'avg_pool':round(statistics.mean(pools)),'median_pool':statistics.median(pools),'max_pool':max(pools)}))
if __name__=='__main__': main()
