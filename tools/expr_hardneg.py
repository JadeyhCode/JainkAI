#!/usr/bin/env python3
"""v0.16a 困难负样本挖掘 rerank：
阶段1 在 train+dev 上训练 feats2 集成；对每题取 top-K 负样本（模型认为像但错的候选）；
阶段2 用 positives + 困难负样本 + 少量易负样本重训。train+dev 训练，val 选 K，locked 只验收。"""
import argparse,json,re,sys,numpy as np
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

def train_clfs(rows,max_n,seeds):
 X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 return clfs

def pick_hard(rows,clfs,max_n,K,hard_cap,seed=1):
 rng=np.random.RandomState(seed); X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  neg=[i for i in np.argsort(-p) if not (abs(cs[i][0]-g)<1e-6)]
  hard=neg[:K]; rest=neg[K:]
  easy=list(rng.choice(rest,size=min(hard_cap,len(rest)),replace=False)) if rest else []
  for i in pos+hard+easy:
   X.append(F[i]); Y.append(1 if abs(cs[i][0]-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def evaluate(clfs,rows,max_n):
 ok=0;n=0;orc=0
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--hard',type=int,default=8)
 ap.add_argument('--easy',type=int,default=8)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 rows=load(a.train)
 clfs=train_clfs(rows,a.max_n,seeds)
 print('stage1 done',file=sys.stderr)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(clfs,load(path),a.max_n)
  print(json.dumps({'set':name,'stage':1,'single':ok,'n':n,'oracle':orc}))
 X,Y=pick_hard(rows,clfs,a.max_n,a.hard,a.easy)
 print('hard rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs2=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=6,random_state=s)
  c.fit(X,Y); clfs2.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(clfs2,load(path),a.max_n)
  print(json.dumps({'set':name,'stage':2,'single':ok,'n':n,'oracle':orc,'hard':a.hard,'easy':a.easy}))
if __name__=='__main__': main()
