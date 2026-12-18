#!/usr/bin/env python3
"""v0.16a 非神经树 selector：train 候选级分类，dev/locked 验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import gsm8k_ruleexec as r, gsm8k_bag as bag, gsm8k_rank as rk
from sklearn.ensemble import RandomForestClassifier, HistGradientBoostingClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def rows(q,gold,rules):
 vals=bag.cands(q,[],rules); X=[];Y=[];V=[]
 for k,v in vals.items():
  if v is None: continue
  X.append(rk.fvec(q,vals,k,v)); Y.append(1 if abs(float(v)-gold)<1e-6 else 0); V.append(v)
 return X,Y,V
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 import os
 if not os.path.exists(a.train): a.train='/mnt/models/v19/train_answer.jsonl'
 rules=r.train_rules(a.train); X=[];Y=[]
 for q,g in load(a.train):
  x,y,v=rows(q,g,rules); X+=x; Y+=y
 X=np.array(X);Y=np.array(Y); print('train rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.08,max_depth=6,random_state=1)
 clf.fit(X,Y)
 n=ok=hit=0
 for q,gold in load(a.test):
  n+=1; vals=bag.cands(q,[],rules)
  cand=[(k,v) for k,v in vals.items() if v is not None]
  if not cand: continue
  hit+=any(abs(float(v)-gold)<1e-6 for k,v in cand)
  Xt=np.array([rk.fvec(q,vals,k,v) for k,v in cand]); p=clf.predict_proba(Xt)[:,1]
  v=cand[int(np.argmax(p))][1]
  ok+=abs(float(v)-gold)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':hit}),file=sys.stderr)
 print(json.dumps({'n':n,'single':ok,'oracle':hit}))
if __name__=='__main__': main()
