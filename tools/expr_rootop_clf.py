#!/usr/bin/env python3
"""v0.16a 根算子分类器：
从 train gold 终式提取根算子（+,-,*,/,leaf），训练 TF-IDF+LR 分类器；
推理：预测根算子，在 top25 候选中只保留该根算子的候选，取最高概率。
干净协议：train6000 训练分类器，probs_clean dump（train6000 单种子模型）作为候选概率；
val 选阈值/模式，locked 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression

def rootop(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 if isinstance(t,ast.BinOp): return {ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(t.op))
 if isinstance(t,ast.Constant): return 'leaf'
 return None

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--dump',default='_bench/artifacts/probs_clean')
 a=ap.parse_args()
 tr=[];y=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  r=rootop(e)
  if r: tr.append(d['question']); y.append(r)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 X=vec.fit_transform(tr)
 clf=LogisticRegression(max_iter=400,class_weight='balanced').fit(X,y)
 print('rootop train rows',len(tr),file=sys.stderr)
 def ev(name):
  recs=json.load(open(a.dump+'/%s.json'%name))
  base=0;ok=0;cov=0;n=0
  for r in recs:
   q=r['q']; cs=r['cands']; g=r['gold']
   base+=abs(cs[0][0]-g)<1e-9
   ro=clf.predict(vec.transform([q]))[0]
   sub=[c for c in cs if rootop(c[2])==ro]
   n+=1
   if sub:
    cov+=1
    ok+=abs(sub[0][0]-g)<1e-9
   else:
    ok+=abs(cs[0][0]-g)<1e-9
  print(name,'base',base,'rootop-filter',ok,'cov',cov,'n',n)
 ev('val'); ev('locked')
if __name__=='__main__': main()
