#!/usr/bin/env python3
"""v0.16b P3：单位违规特征 + 量级先验特征联合 rerank（干净协议）。
- 单位违规：expr_units.unit_feats（窗口启发式单位传播违规数）
- 量级先验：train6000 上 TF-IDF+Ridge 预测 log(gold/max(nums))，候选特征 = |log(v/max) - pred|
train6000 训练 3 种子 HistGB，val/locked 只验收。"""
import argparse,json,re,sys,math,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_units as eu
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import Ridge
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
 # 量级回归器
 trm=[(q,g) for q,g in tr if dp.numbers(q) and g>0]
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=3)
 Xt=vec.fit_transform([q for q,_ in trm])
 yt=np.array([math.log(g/max(dp.numbers(q))) for q,g in trm])
 reg=Ridge(alpha=1.0).fit(Xt,yt)
 print('ridge R2',round(reg.score(Xt,yt),3),flush=True)
 def mfeat(q,v):
  ns=dp.numbers(q)
  if not ns or v<=0: return [0.0,0.0]
  pred=float(reg.predict(vec.transform([q]))[0])
  d=abs(math.log(v/max(ns))-pred)
  return [d, float(d<0.3)]
 def fv(q,v,e,ns):
  return f2.feats2(q,v,e,ns)+eu.unit_feats(q,e)+mfeat(q,v)
 X=[];Y=[]
 for q,g in tr:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([fv(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
