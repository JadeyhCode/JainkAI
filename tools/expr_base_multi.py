#!/usr/bin/env python3
"""v0.16b 基线对比：feats2（无池内特征）在 train6000 下的 10 种子单模型与集成（locked）。"""
import argparse,json,numpy as np
from sklearn.ensemble import HistGradientBoostingClassifier

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--seeds',default='1,2,3,4,5,6,7,8,9,10')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 tr=np.load('_bench/artifacts/hp/train.npz'); X,Y,Q=tr['X'],tr['Y'],tr['Q']
 lo=np.load('_bench/artifacts/hp/locked.npz'); Xl,Yl,Ql=lo['X'],lo['Y'],lo['Q']
 def acc(clfs):
  p=np.mean([c.predict_proba(Xl)[:,1] for c in clfs],axis=0)
  ok=0
  for qi in range(int(Ql.max())+1):
   m=Ql==qi
   if not m.any(): continue
   idx=np.where(m)[0]; ok+=int(Yl[idx[int(np.argmax(p[idx]))]])
  return ok
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y)
  clfs.append(c)
  print('seed',s,'single',acc([c]),flush=True)
 for k in (3,5,10):
  print('ens',k,acc(clfs[:k]),flush=True)
if __name__=='__main__': main()
