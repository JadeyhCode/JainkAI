#!/usr/bin/env python3
"""v0.16a 规则提示 + DP rerank：规则只给候选加特征，不直接给答案。"""
import argparse,json,re,sys,sqlite3,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er
from sklearn.ensemble import HistGradientBoostingClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def ops_of(e): return ''.join(c for c in e if c in '+-*/')
def rule_feats(q,e,rules):
 n=len(dp.numbers(q)); op=ops_of(e)
 kws=set(er.KEYS)&set(q.lower().split()) if False else None
 hit=0
 for r in rules:
  if r[0]==op and r[1]==n and (r[2] in q.lower() or r[2]=='_'): hit+=1
 return [hit, 1.0 if hit else 0.0]
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--rules-db',default='/mnt/models/v16a/expr_rules.db'); a=ap.parse_args()
 rules=sqlite3.connect(a.rules_db).execute('SELECT ops,nnums,keyword,expr FROM rules').fetchall()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(er.feats(q,v,e,ns)+rule_feats(q,e,rules)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1); clf.fit(X,Y)
 ok=0;n=0;oracle=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns)+rule_feats(q,e,rules) for v,e in cands]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
