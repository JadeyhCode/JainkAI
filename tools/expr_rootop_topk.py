#!/usr/bin/env python3
"""v0.16a 根算子 top-k 过滤：
分类器输出根算子概率，保留预测 top-k 根算子的候选（k=2,3），
在保留集合内取概率最高；val 选 k，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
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
 clf=LogisticRegression(max_iter=400,class_weight='balanced').fit(vec.fit_transform(tr),y)
 classes=list(clf.classes_)
 print('rootop classes',classes,file=sys.stderr)
 def ev(name,k):
  recs=json.load(open(a.dump+'/%s.json'%name))
  base=0;ok=0;cov=0;n=0
  for r in recs:
   q=r['q']; cs=r['cands']; g=r['gold']
   base+=abs(cs[0][0]-g)<1e-9
   P=clf.predict_proba(vec.transform([q]))[0]
   top=set(classes[j] for j in np.argsort(-P)[:k])
   sub=[c for c in cs if rootop(c[2]) in top]
   n+=1
   if sub:
    cov+=1; ok+=abs(sub[0][0]-g)<1e-9
   else:
    ok+=abs(cs[0][0]-g)<1e-9
  return ok,base,cov,n
 for k in (1,2,3):
  o,b,cov,n=ev('val',k); print('val k',k,o,'base',b,'cov',cov,flush=True)
 for k in (1,2,3):
  o,b,cov,n=ev('locked',k); print('locked k',k,o,'base',b,'cov',cov,flush=True)
if __name__=='__main__': main()
