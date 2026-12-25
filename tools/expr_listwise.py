#!/usr/bin/env python3
"""v0.16a listwise 特征：对同一题的候选池做 z-score / 排名归一化。
候选级特征（feats2）之外，加“该候选在本题候选池里的相对位置”特征。"""
import sys,numpy as np
sys.path.insert(0,'tools')
import expr_feats2 as f2

def pool_feats(q,cands,ns):
 """cands: [(v,e)] -> np.array shape (m, d)"""
 F=np.array([f2.feats2(q,v,e,ns) for v,e in cands],dtype=float)
 if len(F)==0: return F
 mu=F.mean(0); sd=F.std(0)+1e-9
 Z=(F-mu)/sd
 # rank features for a few key columns: value, length, ops, int, nonneg
 cols=[1,2,4,5,6,7,8,9,10]
 R=np.zeros((len(F),len(cols)))
 for j,c in enumerate(cols):
  order=np.argsort(F[:,c]); r=np.empty(len(F)); r[order]=np.arange(len(F))/max(1,len(F)-1)
  R[:,j]=r
 return np.hstack([F,Z,R])
