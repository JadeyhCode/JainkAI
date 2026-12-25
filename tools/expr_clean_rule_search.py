#!/usr/bin/env python3
"""v0.16a 规则搜索（干净协议）：train6000 训练单种子 feats2，val1473 搜后处理规则，
locked 只验收。规则 = 概率 + 候选结构特征线性项。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def fvec(q,c):
 v,p,e=c; ns=dp.numbers(q); lv=leaves(e); qs=set(round(x,6) for x in ns); lvs=set(round(x,6) for x in lv)
 return [p, float(abs(v-round(v))<1e-9), float(v>=0), float(any(abs(v-x)<1e-9 for x in ns)),
         float(v>max(ns)) if ns else 0.0, float(v<min(ns)) if ns else 0.0,
         float(sum(e.count(o) for o in '+-*/')), float(len(lv)), float(lvs>=qs) if qs else 0.0,
         float(len(lvs&qs))/max(1,len(qs)), float(len(lvs-qs))]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--probs',default='_bench/artifacts/probs_clean')
 ap.add_argument('--out',default='')
 a=ap.parse_args()
 val=json.load(open(a.probs+'/val.json')); locked=json.load(open(a.probs+'/locked.json'))
 best=None
 # 只搜单特征权重（避免过拟合）
 for feat_i in range(1,11):
  for w in (-0.5,-0.3,-0.2,-0.1,-0.05,0.05,0.1,0.2,0.3,0.5):
   ok=0
   for r in val:
    cs=r['cands']; S=[c[1]+w*fvec(r['q'],c)[feat_i] for c in cs]
    ok+=abs(cs[int(np.argmax(S))][0]-r['gold'])<1e-9
   if best is None or ok>best[0]: best=(ok,feat_i,w)
 print('val best',best,file=sys.stderr)
 ok=0;okb=0
 for r in locked:
  cs=r['cands']; S=[c[1]+best[2]*fvec(r['q'],c)[best[1]] for c in cs]
  ok+=abs(cs[int(np.argmax(S))][0]-r['gold'])<1e-9
  okb+=abs(cs[0][0]-r['gold'])<1e-9
 print(json.dumps({'val_best':best[0],'feat':best[1],'w':best[2],'locked':ok,'locked_base':okb}))
if __name__=='__main__': main()
