#!/usr/bin/env python3
"""v0.16a 两视图概率融合：feats2 + feats9（usage 集合），各 3 种子。
train+dev 训练，val 选权重，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_feats9 as f9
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
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 us=f9.UsageSet(a.train)
 def views(q,v,e,ns):
  return f2.feats2(q,v,e,ns), f2.feats2(q,v,e,ns)+us.feats(q,e,ns)
 X1=[];X2=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   a1,a2=views(q,v,e,ns); X1.append(a1); X2.append(a2); Y.append(1 if abs(v-g)<1e-6 else 0)
 X1=np.array(X1);X2=np.array(X2);Y=np.array(Y); print('rows',len(Y),file=sys.stderr)
 ms=[]
 for X in (X1,X2):
  clfs=[]
  for s in seeds:
   c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
   c.fit(X,Y); clfs.append(c)
  ms.append(clfs)
 for name,path in [('val',a.val),('test',a.test)]:
  for w in (0.0,0.25,0.5,0.75,1.0):
   ok=0;n=0
   for q,g in load(path):
    ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
    if not allv: continue
    cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
    A=np.array([views(q,v,e,ns)[0] for v,e in cs])
    B=np.array([views(q,v,e,ns)[1] for v,e in cs])
    pa=np.mean([c.predict_proba(A)[:,1] for c in ms[0]],axis=0)
    pb=np.mean([c.predict_proba(B)[:,1] for c in ms[1]],axis=0)
    p=(1-w)*pa+w*pb
    v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6; n+=1
   print(json.dumps({'set':name,'w':w,'single':ok,'n':n}))
if __name__=='__main__': main()
