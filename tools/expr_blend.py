#!/usr/bin/env python3
"""v0.16a 特征集混合：baseline feats 与 feats2 各训练一组 HistGB，概率平均。
不同特征视图的模型集成；train/val 不碰 locked。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def views(q,v,e,ns):
 return er.feats(q,v,e,ns), f2.feats2(q,v,e,ns)

def build(data,max_n):
 X1=[];X2=[];Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   a,b=views(q,v,e,ns); X1.append(a); X2.append(b); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X1),np.array(X2),np.array(Y)

def evaluate(models,data,max_n):
 ok=0;n=0;orc=0
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  A=np.array([er.feats(q,v,e,ns) for v,e in cs])
  B=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=0.5*np.mean([c.predict_proba(A)[:,1] for c in models['base']],axis=0)+0.5*np.mean([c.predict_proba(B)[:,1] for c in models['f2']],axis=0)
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
 X1,X2,Y=build(load(a.train),a.max_n)
 print('rows',len(Y),'pos',Y.sum(),file=sys.stderr)
 models={'base':[],'f2':[]}
 for s in seeds:
  c1=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
  c1.fit(X1,Y); models['base'].append(c1)
  c2=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
  c2.fit(X2,Y); models['f2'].append(c2)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(models,load(path),a.max_n)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
