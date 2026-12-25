#!/usr/bin/env python3
"""v0.16a 隐式常量 DP 候选 + 集成 rerank。
候选池 = 题干数字 + 隐式常量（half/twice/third/quarter/dozen/pair/week/day/hour/year）一起做 DP。
特征用题干原始数字（这样“叶值=题干数字”仍有意义），隐式常量作为表达式里的常量出现。
train(+dev) 训练，val 选型，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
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

def implicit_consts(q):
 s=q.lower(); out=[]
 for w,c in [('dozen',12),('pair',2),('quarter',0.25),('third',1/3),('double',2),('twice',2),('half',0.5)]:
  if re.search(r'\b'+re.escape(w)+r'\b',s): out.append(c)
 if 'week' in s: out.append(7)
 if 'day' in s and ('hour' in s or 'minute' in s): out.append(24)
 if 'hour' in s and 'minute' in s: out.append(60)
 if 'year' in s and 'month' in s: out.append(12)
 return out

def cands(q,max_n=4):
 ns=dp.numbers(q)
 ex=implicit_consts(q)
 allnums=ns+ex
 a=dp.enum(allnums,min(max_n,len(allnums))) if allnums else {}
 # 去重：同值保留最短表达式；同时保留纯 DP 表达式（无隐式常量）优先
 out={}
 for v,e in a.items():
  out[v]=e
 return ns,out

def build(data,max_n):
 X=[];Y=[]
 for q,g in data:
  ns,allv=cands(q,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def evaluate(clfs,data,max_n):
 ok=0;n=0;orc=0
 for q,g in data:
  ns,allv=cands(q,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--iter',type=int,default=150)
 ap.add_argument('--lr',type=float,default=0.08)
 ap.add_argument('--depth',type=int,default=6)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_n)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(clfs,load(path),a.max_n)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
