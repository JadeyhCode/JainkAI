#!/usr/bin/env python3
"""v0.16a 诚实选型：train6000_clean 训练 feats2，val1473 上网格搜索后处理规则，
locked 只验收。规则 = 在模型概率上加若干简单特征权重（整数/非负/量级/题干数字等）。"""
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

def post(q,ns,cs,p):
 # 后处理特征：整数、非负、是否题干数字、是否超过最大数、量级比
 F=[]
 for (v,e),pp in zip(cs,p):
  F.append([pp, float(v==int(v)), float(v>=0),
            float(any(abs(v-x)<1e-9 for x in ns)),
            float(v>max(ns)) if ns else 0.0,
            v/max(1,max(ns)) if ns else 0.0,
            float(abs(v)<1e-9)])
 return np.array(F)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X); Y=np.array(Y); print('rows',len(X),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 def prep(rows):
  out=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   out.append((q,g,ns,cs,p))
  return out
 val=prep(load(a.val)); locked=prep(load(a.test))
 grid=[(1.0,w1,w2,w3,w4,0.0,0.0) for w1 in (0,0.05,0.1,0.2) for w2 in (0,0.05,0.1,0.2)
       for w3 in (0,0.05,0.1,0.2) for w4 in (0,0.05,0.1,0.2)]
 best=None
 for w in grid:
  ok=0
  for q,g,ns,cs,p in val:
   S=post(q,ns,cs,p)@np.array(w); ok+=abs(cs[int(np.argmax(S))][0]-g)<1e-9
  if best is None or ok>best[0]: best=(ok,w)
 print('val best',best,file=sys.stderr)
 w=best[1]
 for name,rows in [('val',val),('locked',locked)]:
  ok=0
  for q,g,ns,cs,p in rows:
   S=post(q,ns,cs,p)@np.array(w); ok+=abs(cs[int(np.argmax(S))][0]-g)<1e-9
  print(json.dumps({'set':name,'single':ok,'n':len(rows),'w':list(w)}))
if __name__=='__main__': main()
