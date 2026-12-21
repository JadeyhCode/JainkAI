#!/usr/bin/env python3
"""v0.16b 超参扫描（干净协议）：
用缓存的 feats2 特征矩阵（train6000 训练，val 选型，locked 只验收）。
配置：max_iter / learning_rate / max_depth / min_samples_leaf / l2 / max_leaf_nodes。
单种子 seed=1 先扫，最优配置再多种子验证。"""
import argparse,json,numpy as np
from sklearn.ensemble import HistGradientBoostingClassifier

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--dir',default='_bench/artifacts/hp')
 ap.add_argument('--seed',type=int,default=1)
 ap.add_argument('--configs',default='')
 a=ap.parse_args()
 tr=np.load(a.dir+'/train.npz'); X,Y,Q=tr['X'],tr['Y'],tr['Q']
 va=np.load(a.dir+'/val.npz'); Xv,Yv,Qv=va['X'],va['Y'],va['Q']
 lo=np.load(a.dir+'/locked.npz'); Xl,Yl,Ql=lo['X'],lo['Y'],lo['Q']
 def acc(X,Y,Q,clf):
  p=clf.predict_proba(X)[:,1]
  nq=int(Q.max())+1
  ok=0
  for qi in range(nq):
   m=Q==qi
   if not m.any(): continue
   # 用原始 gold 判断：选 p 最大者的 Y
   idx=np.where(m)[0]
   best=idx[int(np.argmax(p[idx]))]
   ok+=int(Y[best])
  return ok
 cfgs=[
  dict(max_iter=150,learning_rate=0.08,max_depth=6),
  dict(max_iter=300,learning_rate=0.05,max_depth=6),
  dict(max_iter=200,learning_rate=0.08,max_depth=8),
  dict(max_iter=150,learning_rate=0.08,max_depth=4),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,min_samples_leaf=50),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,min_samples_leaf=20),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,l2_regularization=1.0),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,l2_regularization=10.0),
  dict(max_iter=300,learning_rate=0.03,max_depth=6),
  dict(max_iter=400,learning_rate=0.05,max_depth=5),
  dict(max_iter=150,learning_rate=0.15,max_depth=6),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,max_leaf_nodes=15),
  dict(max_iter=150,learning_rate=0.08,max_depth=6,max_leaf_nodes=63),
 ]
 best=None
 for i,c in enumerate(cfgs):
  clf=HistGradientBoostingClassifier(random_state=a.seed,**c).fit(X,Y)
  av=acc(Xv,Yv,Qv,clf); al=acc(Xl,Yl,Ql,clf)
  print(i,json.dumps(c),'val',av,'locked',al,flush=True)
  if best is None or av>best[0]: best=(av,i,c,al)
 print('BEST',best)
if __name__=='__main__': main()
