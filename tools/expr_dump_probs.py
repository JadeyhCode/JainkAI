#!/usr/bin/env python3
"""v0.16a 导出全模型候选概率（含 top-K 表达式），供离线后处理分析。
train+dev 训练，dev/locked 只导出不选型。"""
import argparse,json,os,re,sys,numpy as np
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
 ap.add_argument('--out',default='_bench/artifacts/probs')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--topk',type=int,default=25)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 os.makedirs(a.out,exist_ok=True)
 for name,path in [('dev','tests/data/gsm8k_dev200.jsonl'),('locked','tests/data/gsm8k_holdout200.jsonl')]:
  recs=[]
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   order=np.argsort(-p)[:a.topk]
   recs.append({'q':q,'gold':g,'ns':ns,'cands':[[float(cs[i][0]),float(p[i]),cs[i][1]] for i in order]})
  json.dump(recs,open(os.path.join(a.out,name+'.json'),'w'))
  print(name,len(recs),file=sys.stderr)
if __name__=='__main__': main()
