#!/usr/bin/env python3
"""v0.16a GSM8K 干净最好配置一键复现：
expr_dp max_n=4 候选 + expr_feats2 特征 + 3 种子 HistGB 集成（train+dev 训练，locked 只验收）。
用法：python3 tools/gsm8k_best.py --dump _bench/artifacts/locked_pred.json
"""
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
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--dump',default='')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('train rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 ok=0;n=0;orc=0; recs=[]
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
  idx=int(np.argmax(p)); v=cs[idx][0]; ok+=abs(v-g)<1e-6
  recs.append({'q':q,'gold':g,'pred':v,'pred_expr':cs[idx][1],'n':len(cs)})
 if a.dump:
  os.makedirs(os.path.dirname(a.dump) or '.',exist_ok=True)
  json.dump(recs,open(a.dump,'w'))
 print(json.dumps({'test':a.test,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
