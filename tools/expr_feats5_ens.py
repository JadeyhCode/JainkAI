#!/usr/bin/env python3
"""v0.16a 特征集5集成 rerank：feats2 + 学到的表达式骨架条件概率。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats5 as f5
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def build(data,max_n,model):
 X=[];Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f5.feats5(q,v,e,ns,model)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def evaluate(clfs,data,max_n,model):
 ok=0;n=0;orc=0
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f5.feats5(q,v,e,ns,model) for v,e in cs])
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
 ap.add_argument('--iter',type=int,default=150)
 ap.add_argument('--lr',type=float,default=0.08)
 ap.add_argument('--depth',type=int,default=6)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 model=f5.load_model()
 X,Y=build(load(a.train),a.max_n,model)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(clfs,load(path),a.max_n,model)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
