#!/usr/bin/env python3
"""v0.16a 方法级分类：train question -> 正确候选方法；TF-IDF + linear/RF（非神经）。"""
import argparse,json,re,sys,os,numpy as np
sys.path.insert(0,'tools')
import gsm8k_ruleexec as r, gsm8k_bag as bag
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import RandomForestClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def data(p,rules):
 X=[];Y=[];Q=[]
 for q,g in load(p):
  vals=bag.cands(q,[],rules); cand=[(k,v) for k,v in vals.items() if v is not None]
  if not cand: continue
  good=[k for k,v in cand if abs(float(v)-g)<1e-6]
  if not good: continue
  X.append(q);Y.append(good[0]);Q.append(cand)
 return X,Y,Q
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 if not os.path.exists(a.train): a.train='/mnt/models/v19/train_answer.jsonl'
 rules=r.train_rules(a.train); X,Y,_=data(a.train,rules)
 vec=TfidfVectorizer(analyzer='word',ngram_range=(1,2),min_df=2,sublinear_tf=True); Xt=vec.fit_transform(X)
 clf=LogisticRegression(max_iter=500,class_weight='balanced'); clf.fit(Xt,Y)
 ok=0;n=0;oracle=0
 for q,gold in load(a.test):
  n+=1; vals=bag.cands(q,[],rules); cand=[(k,v) for k,v in vals.items() if v is not None]
  if not cand: continue
  oracle+=any(abs(float(v)-gold)<1e-6 for k,v in cand)
  pred=clf.predict(vec.transform([q]))[0]
  d=dict(cand); v=d.get(pred)
  ok+=v is not None and abs(float(v)-gold)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle,'classes':len(clf.classes_)}),file=sys.stderr)
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
