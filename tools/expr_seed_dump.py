#!/usr/bin/env python3
"""v0.16a 单种子 top-K 概率导出（train+dev 训练，locked/val 只导出）。
用法：python3 tools/expr_seed_dump.py --seed N --out _bench/artifacts/seeddump/N.json"""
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
 ap.add_argument('--seed',type=int,required=True)
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--out',default='')
 ap.add_argument('--topk',type=int,default=15)
 a=ap.parse_args()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X); Y=np.array(Y)
 c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed)
 c.fit(X,Y)
 recs=[]
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=c.predict_proba(F)[:,1]
  order=np.argsort(-p)[:a.topk]
  recs.append({'q':q,'gold':g,'cands':[[float(cs[i][0]),float(p[i]),cs[i][1]] for i in order]})
 out=a.out or '_bench/artifacts/seeddump/%d.json'%a.seed
 os.makedirs(os.path.dirname(out),exist_ok=True)
 json.dump(recs,open(out,'w'))
 ok=sum(1 for r in recs if abs(r['cands'][0][0]-r['gold'])<1e-9)
 print(json.dumps({'seed':a.seed,'single':ok,'n':len(recs)}))
if __name__=='__main__': main()
