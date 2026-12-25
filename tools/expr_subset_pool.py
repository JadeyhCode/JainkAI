#!/usr/bin/env python3
"""v0.16b：题干数字 >4 时的子集并集池。
dp.enum(nums,4) 只取前 4 个数字（nums[:4]），对 >4 数字的题会丢掉后面的数字。
本工具：对 >4 数字的题，枚举所有 4-子集，合并各子集的 DP 候选（按值去重）。
训练用标准前4池（train6000 3 种子 feats2 HistGB），推理时对 >4 数字题用并集池。
locked 只验收。"""
import argparse,itertools,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def pool_union(q,max_n=4):
 ns=dp.numbers(q)
 if len(ns)<=max_n: return dp.enum(ns,max_n)
 out={}
 for sub in itertools.combinations(ns,max_n):
  for v,e in dp.enum(list(sub),max_n).items():
   if v not in out or len(e)<len(out[v]): out[v]=e
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;okbase=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q)
   a0=dp.enum(ns,4)
   if not a0: continue
   n+=1
   orc+=any(abs(v-g)<1e-6 for v in a0)
   cs=[(v,e) for v,e in a0.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   okbase+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
   # 扩展池
   if len(ns)>4:
    au=pool_union(q,4)
    cs2=[(v,e) for v,e in au.items() if abs(v)<1e9]
    F2=np.array([f2.feats2(q,v,e,ns) for v,e in cs2])
    p2=np.mean([c.predict_proba(F2)[:,1] for c in clfs],axis=0)
    ok+=abs(cs2[int(np.argmax(p2))][0]-g)<1e-6
   else:
    ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'base':okbase,'subset_pool':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
