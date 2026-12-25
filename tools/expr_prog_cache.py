#!/usr/bin/env python3
"""v0.16b P4：把 worked-trace 程序执行器对 train6000/val/locked 的候选缓存到磁盘
（供 DP+program 并集 rerank 复用）。输出 JSONL：{question, cands:[{v, sim}]}。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import expr_program_exec as pe

def load_q(p):
 out=[]
 for l in open(p):
  try: out.append(json.loads(l)['question'])
  except: pass
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--out',default='_bench/artifacts/prog_cands')
 ap.add_argument('--k',type=int,default=20)
 ap.add_argument('--only',default='')
 a=ap.parse_args()
 import os
 os.makedirs(a.out,exist_ok=True)
 pm=pe.ProgramModel(k=a.k)
 sets={'train':('/mnt/models/v16a/train6000_clean.jsonl','train.jsonl'),
       'val':('/mnt/models/v16a/val1473.jsonl','val.jsonl'),
       'locked':('tests/data/gsm8k_holdout200.jsonl','locked.jsonl')}
 for name,(path,fn) in sets.items():
  if a.only and a.only!=name: continue
  out=open(os.path.join(a.out,fn),'w')
  qs=load_q(path); n=0
  for q in qs:
   c=pm.candidates_ordered(q)
   out.write(json.dumps({'q':q,'cands':[[v,float(s)] for v,s in c]},ensure_ascii=False)+'\n')
   n+=1
   if n%500==0: print(name,n,flush=True)
  out.close(); print(name,'done',n,flush=True)
if __name__=='__main__': main()
