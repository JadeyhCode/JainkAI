#!/usr/bin/env python3
"""v0.16a 题面-候选算子文本余弦相似度特征（快速版）：
候选表达式 → 算子 token 串（op+ / op- / op* / op/），与题面 TF-IDF 向量的余弦；
作为 feats2 补充特征。train6000 训练，val/locked 只验收。"""
import argparse,json,re,sys,numpy as np
from scipy import sparse
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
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
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 tr=load(a.train)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 vec.fit([q for q,_ in tr])
 vocab=vec.vocabulary_
 # 算子 token 的列索引（若不在 vocab 则无贡献）
 opcol={o:vocab.get('op'+o) for o in '+-*/'}
 def sims(q,exprs):
  qv=vec.transform([q])  # 1×V
  out=[]
  for e in exprs:
   cols=[opcol[o] for o in '+-*/' if opcol[o] is not None and o in e]
   if not cols: out.append(0.0); continue
   out.append(float(qv[:,cols].sum()))
  return out
 def fv(q,v,e,ns,sim):
  return f2.feats2(q,v,e,ns)+[sim]
 X=[];Y=[]
 for q,g in tr:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  ss=sims(q,[e for _,e in cs])
  for (v,e),s in zip(cs,ss):
   X.append(fv(q,v,e,ns,s)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   ss=sims(q,[e for _,e in cs])
   F=np.array([fv(q,v,e,ns,s) for (v,e),s in zip(cs,ss)])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
