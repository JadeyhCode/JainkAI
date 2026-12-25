#!/usr/bin/env python3
"""v0.16a 特征消融：val1473 上逐组去掉特征，看哪组真的有用；不碰 locked 选型。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_rerank as er
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def rows(data,max_n,fn):
 X=[];Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fn(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 a=ap.parse_args()
 base_n=len(er.feats('x',1,'1',[1]))
 def drop_groups(keep):
  def fn(q,v,e,ns):
   f=f2.feats2(q,v,e,ns)
   out=list(f[:base_n])
   ext=f[base_n:]
   for i,x in enumerate(ext):
    if i in keep: out.append(x)
   return out
  return fn
 variants={
  'all_ext':drop_groups(set(range(16))),
  'no_ext':drop_groups(set()),
  'only_implicit':drop_groups({8,9,10,11,12,13,14,15}),
  'only_mid':drop_groups({0,1,2,3,4,5,6,7}),
 }
 val=load(a.val)
 for name,fn in variants.items():
  X,Y=rows(load(a.train),a.max_n,fn)
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1)
  c.fit(X,Y)
  ok=0;n=0
  for q,g in val:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   n+=1
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([fn(q,v,e,ns) for v,e in cs])
   p=c.predict_proba(F)[:,1]
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'variant':name,'val':ok,'n':n}))
if __name__=='__main__': main()
