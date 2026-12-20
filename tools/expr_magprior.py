#!/usr/bin/env python3
"""v0.16a 量级先验 verifier：TF-IDF+Ridge 从题干预测 log(gold/max(question numbers))，
作为候选重排的软约束（乘性打分，权重 w 在 val1473 上选）。train6000 训练。"""
import argparse,json,re,sys,math,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import Ridge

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
 ap.add_argument('--train-dump',default='_bench/artifacts/probs_clean')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 # train ridge on train6000 only (honest)
 tr=[(q,g) for q,g in load(a.train) if dp.numbers(q) and g>0]
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=3)
 X=vec.fit_transform([q for q,_ in tr])
 y=np.array([math.log(g/max(dp.numbers(q))) for q,g in tr])
 reg=Ridge(alpha=1.0).fit(X,y)
 def dump(name,path):
  ok=0;n=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   pred=float(reg.predict(vec.transform([q]))[0])
   base=max(cs,key=lambda c:c[0])  # placeholder
   n+=1
  return n
 print('train R2',round(reg.score(X,y),3))
 # 使用已导出的概率 dump 选 w（val），locked 只验收
 import os
 val=json.load(open(a.train_dump+'/val.json'))
 lock=json.load(open(a.train_dump+'/locked.json'))
 def ev(rows,w):
  ok=0
  for r in rows:
   q=r['q']; ns=dp.numbers(q)
   if not ns: continue
   pred=float(reg.predict(vec.transform([q]))[0])
   def sc(c):
    v=c[0]
    mag=-abs(math.log(v/max(ns))-pred) if v>0 else -10
    return math.log(max(c[1],1e-9))+w*mag
   best=max(r['cands'],key=sc)
   ok+=abs(best[0]-r['gold'])<1e-9
  return ok
 best=(0,None)
 for w in (0.0,0.1,0.2,0.3,0.5,0.8,1.0,1.5,2.0):
  o=ev(val,w)
  if o>best[0]: best=(o,w)
 print(json.dumps({'val_best':best[0],'w':best[1],'locked':ev(lock,best[1]),'locked_base':ev(lock,0.0)}))
if __name__=='__main__': main()
