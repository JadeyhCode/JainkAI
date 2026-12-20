#!/usr/bin/env python3
"""v0.16a 并集候选池：DP(max_n=4) 值 + gsm8k_bag 符号程序候选值。
用多进程生成并缓存到 JSON；纯符号（bag 规则从 train 学；role 用 procedure_train6k，ilp 用 train steps）。"""
import argparse,json,multiprocessing as mp,os,re,sys,time
sys.path.insert(0,'tools')

_RULES=None

def init(train_path):
 global _RULES
 import gsm8k_ruleexec as r
 _RULES=r.train_rules(train_path)

def work(q):
 import gsm8k_bag as bag
 try: vals=bag.cands(q,[],_RULES)
 except Exception: vals={}
 out={}
 for k,v in vals.items():
  if v is None: continue
  try: fv=float(v)
  except Exception: continue
  if abs(fv)>1e9: continue
  out.setdefault(k,round(fv,6))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--out',default='_bench/artifacts/bag_cands.json')
 ap.add_argument('--workers',type=int,default=8)
 a=ap.parse_args()
 qs=[]
 for p in ['/mnt/models/v16a/train_dev_full.jsonl','/mnt/models/v16a/val1473.jsonl','tests/data/gsm8k_holdout200.jsonl']:
  for l in open(p):
   try: d=json.loads(l)
   except: continue
   qs.append(d['question'])
 qs=list(dict.fromkeys(qs))
 print('questions',len(qs),flush=True)
 t=time.time()
 with mp.Pool(a.workers,initializer=init,initargs=(a.train,)) as pool:
  res=pool.map(work,qs,chunksize=8)
 out={q:r for q,r in zip(qs,res)}
 os.makedirs(os.path.dirname(a.out),exist_ok=True)
 json.dump(out,open(a.out,'w'))
 print('done',len(out),'elapsed',round(time.time()-t,1),flush=True)
if __name__=='__main__': main()
