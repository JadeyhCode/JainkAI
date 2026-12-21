#!/usr/bin/env python3
"""v0.16b 超参扫描准备：缓存 feats2 特征矩阵（train6000/val/locked），供多次 HistGB 训练复用。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--out',default='_bench/artifacts/hp')
 a=ap.parse_args()
 import os
 os.makedirs(a.out,exist_ok=True)
 sets={'train':('/mnt/models/v16a/train6000_clean.jsonl','train'),
       'val':('/mnt/models/v16a/val1473.jsonl','val'),
       'locked':('tests/data/gsm8k_holdout200.jsonl','locked')}
 for name,(path,fn) in sets.items():
  X=[];Y=[];Q=[]
  for qi,(q,g) in enumerate(load(path)):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0); Q.append(qi)
  X=np.array(X,dtype=np.float64); Y=np.array(Y,dtype=np.int8); Q=np.array(Q,dtype=np.int32)
  np.savez(os.path.join(a.out,fn+'.npz'),X=X,Y=Y,Q=Q)
  print(name,X.shape,int(Y.sum()),flush=True)
if __name__=='__main__': main()
