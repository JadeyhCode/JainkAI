#!/usr/bin/env python3
"""v0.16a 题目级“答案是否 > 题干最大数”门控：
train6000 训练 TF-IDF+LR 二分类器（标签 = gold > max(question numbers)），
对 val/locked 预测 p；再用 p 作为候选重排特征：
  候选 v 的加分 = (p-0.5) * 2 * (v > max(ns))
train 学，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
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
 tr=[]
 for q,g in load(a.train):
  ns=dp.numbers(q)
  if ns: tr.append((q,1 if g>max(ns) else 0))
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 Xt=vec.fit_transform([q for q,_ in tr]); yt=np.array([y for _,y in tr])
 gate=LogisticRegression(max_iter=500,class_weight='balanced').fit(Xt,yt)
 # 候选 rerank 模型：feats2 + 门控特征
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  p=float(gate.predict_proba(vec.transform([q]))[0,1])
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)+[p, float(v>max(ns)) if ns else 0.0, (p-0.5)*(1 if ns and v>max(ns) else 0)])
   Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X); Y=np.array(Y); print('rows',len(X),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0;okbase=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   p=float(gate.predict_proba(vec.transform([q]))[0,1])
   F=np.array([f2.feats2(q,v,e,ns)+[p,float(v>max(ns)) if ns else 0.0,(p-0.5)*(1 if ns and v>max(ns) else 0)] for v,e in cs])
   pr=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(pr))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
