#!/usr/bin/env python3
"""v0.16a 两阶段选择：先用子集分类器（train6000 训练）选出 top-1 数字子集，
再在该子集内的候选表达式中用 feats2 3 种子模型（train+dev 训练）选 top1。
val 只观察，locked 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.ensemble import HistGradientBoostingClassifier

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return set()
 def rec(n):
  if isinstance(n,ast.Constant): return {round(float(n.value),6)}
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)|rec(n.right)
  return set()
 return rec(t)

def sub_feats(S,ns):
 S=sorted(S)
 return [len(S),float(len(S)==1),float(len(S)==2),float(len(S)==3),float(len(S)==4),
         max(S) if S else 0, min(S) if S else 0, sum(S),
         float(max(ns) in S), float(len(S)==len(ns)),
         float(all(x>0 for x in S)), len(set(S)),
         sum(1 for x in S if x==int(x)),
         (max(S)/max(ns)) if S and ns and max(ns) else 0]

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def groups(q,allv):
 ns=dp.numbers(q); qs=set(round(x,6) for x in ns)
 subs={}
 for v,e in allv.items():
  if abs(v)>1e9: continue
  s=frozenset(leaves(e)&qs); subs.setdefault(s,[]).append((v,e))
 return ns,qs,subs

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2,max_features=5000)
 tr=load(a.train); vec.fit([q for q,_ in tr])
 # 子集分类器
 X=[];Y=[]
 for q,g in tr:
  allv=dp.enum(dp.numbers(q),4)
  if not allv: continue
  ns,qs,subs=groups(q,allv)
  golds=[e for v,e in allv.items() if abs(v-g)<1e-9]
  if not golds: continue
  gsub=frozenset(leaves(golds[0])&qs)
  t=vec.transform([q]).toarray()[0][:200]
  for s in subs:
   X.append(sub_feats(s,ns)+list(t)); Y.append(1 if s==gsub else 0)
 subclf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1).fit(np.array(X),np.array(Y))
 # 表达式 rerank 模型（train+dev 3 种子）
 Xr=[];Yr=[]
 for q,g in load('/mnt/models/v16a/train_dev_full.jsonl'):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   Xr.append(f2.feats2(q,v,e,ns)); Yr.append(1 if abs(v-g)<1e-6 else 0)
 Xr=np.array(Xr);Yr=np.array(Yr)
 rclfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(Xr,Yr); rclfs.append(c)
 print('models trained',len(Xr),flush=True)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0;ok_sub_only=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-9 for v in allv)
   ns2,qs,subs=groups(q,allv)
   t=vec.transform([q]).toarray()[0][:200]
   keys=list(subs)
   F=np.array([sub_feats(s,ns2)+list(t) for s in keys])
   p=subclf.predict_proba(F)[:,1]
   best=keys[int(np.argmax(p))]
   cand=subs[best]
   ok_sub_only+=any(abs(v-g)<1e-9 for v,e in cand)
   Fc=np.array([f2.feats2(q,v,e,ns) for v,e in cand])
   pr=np.mean([c.predict_proba(Fc)[:,1] for c in rclfs],axis=0)
   pick=cand[int(np.argmax(pr))]
   ok+=abs(pick[0]-g)<1e-9
  print(json.dumps({'set':name,'n':n,'two_stage':ok,'subset_oracle':ok_sub_only,'oracle':orc}),flush=True)
if __name__=='__main__': main()
