#!/usr/bin/env python3
"""v0.16a DP 表达式 + 候选池融合 rerank。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er, gsm8k_bag as bag, gsm8k_ruleexec as r
from sklearn.ensemble import HistGradientBoostingClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def candidates(q,rules,max_n=4):
 ns=dp.numbers(q); allv=dp.enum(ns,max_n)
 vals={e:v for v,e in allv.items()}  # expr -> value
 try:
  cv=bag.cands(q,[],rules)
  for k,v in cv.items():
   if v is not None: vals.setdefault(f'cand {k}',v)
 except Exception: pass
 return ns,vals
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v19/train_full.jsonl'); ap.add_argument('--max-n',type=int,default=4); a=ap.parse_args()
 rules=r.train_rules(a.train); X=[];Y=[]
 for q,g in load(a.train):
  ns,vals=candidates(q,rules,a.max_n)
  for e,v in vals.items():
   X.append(er.feats(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1); clf.fit(X,Y)
 ok=0;n=0;oracle=0
 for q,g in load(a.test):
  ns,vals=candidates(q,rules,a.max_n)
  if not vals: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in vals.values())
  cands=[(e,v) for e,v in vals.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns) for e,v in cands]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][1]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
