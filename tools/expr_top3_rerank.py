#!/usr/bin/env python3
"""v0.16a 两阶段 top3 重排：第一阶段 feats2 集成取 top3，第二阶段用简单数值合理性
（整数、非负、量级相对题干、是否题干数字）线性打分重排。规则权重在 dev200 上用网格选，
locked 只验收（dev200 与 train 不重合）。"""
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

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--dev',default='tests/data/gsm8k_dev200.jsonl')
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
 X=np.array(X,dtype=np.float64); Y=np.array(Y); print('rows',len(X),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 def top3(q):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: return None
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs],dtype=np.float64)
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  order=np.argsort(-p)[:3]
  return ns,[(cs[i][0],cs[i][1],float(p[i])) for i in order]
 def simple(q,ns,cs):
  # 数值合理性特征：整数、非负、量级、是否题干数字
  out=[]
  for v,e,p in cs:
   out.append([p, float(v==int(v)), float(v>=0), float(abs(v)<=1e6),
               float(any(abs(v-x)<1e-9 for x in ns)), v/max(1,max(ns)) if ns else 0,
               float(v>max(ns)) if ns else 0])
  return np.array(out)
 dev=[(q,g,top3(q)) for q,g in load(a.dev)]
 locked=[(q,g,top3(q)) for q,g in load(a.test)]
 weights=[(w0,w1,w2,w3,w4,w5,w6) for w0 in (1.0,) for w1 in (0,0.1,0.3) for w2 in (0,0.1,0.3)
          for w3 in (0,0.1) for w4 in (0,0.1,0.2) for w5 in (0,0.05,0.1) for w6 in (0,0.05,0.1)]
 best=None
 for w in weights:
  ok=0;n=0
  for q,g,res in dev:
   if not res: continue
   ns,cs=res; S=simple(q,ns,cs)@np.array(w); v=cs[int(np.argmax(S))][0]
   ok+=abs(v-g)<1e-9; n+=1
  if best is None or ok>best[0]: best=(ok,w)
 print('dev best',best,file=sys.stderr)
 w=best[1]
 for name,rows in [('dev',dev),('locked',locked)]:
  ok=0;n=0
  for q,g,res in rows:
   if not res: continue
   ns,cs=res; S=simple(q,ns,cs)@np.array(w); v=cs[int(np.argmax(S))][0]
   ok+=abs(v-g)<1e-9; n+=1
  print(json.dumps({'set':name,'single':ok,'n':n,'w':list(w)}))
if __name__=='__main__': main()
