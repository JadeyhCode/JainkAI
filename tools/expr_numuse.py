#!/usr/bin/env python3
"""v0.16a 逐数字“是否被使用”分类器：
从 train gold 表达式（worked trace 终式）给每个题干数字标 used=是否作为叶子出现；
训练 数字局部上下文+数值特征 → P(used)；候选表达式按
  score = sum_{i in L} log p_i + sum_{i not in L} log(1-p_i)
作为对数似然特征/重排项。train6000 训练，val 选权重，locked 只验收。"""
import argparse,ast,json,re,sys,math,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return set()
 def rec(n):
  if isinstance(n,ast.Constant): return {round(float(n.value),6)}
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)|rec(n.right)
  return set()
 return rec(t)

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def num_items(q):
 out=[]
 for i,m in enumerate(re.finditer(r'\d[\d,]*(?:\.\d+)?',q)):
  v=float(m.group(0).replace(',',''))
  a=max(0,m.start()-30); b=min(len(q),m.end()+30)
  out.append((v,i,q[a:b].lower()))
 return out

def feat(i,v,ctx,ns):
 words=[w for w in re.findall(r'[a-z]+',ctx)]
 f=[float(i), float(len(ns)), float(i==0), float(i==len(ns)-1),
    float('$' in ctx), float('each' in ctx or 'per' in ctx),
    float('total' in ctx or 'altogether' in ctx),
    float('left' in ctx or 'remain' in ctx),
    float('more' in ctx or 'less' in ctx),
    v, math.log1p(abs(v)),
    float(v==max(ns)) if ns else 0.0, float(v==min(ns)) if ns else 0.0,
    float(v==int(v))]
 return f

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 # 1) 训练逐数字 used 分类器
 tr_ctx=[];tr_y=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  lv=leaves(e)
  ns=[v for v,_,_ in num_items(d['question'])]
  for v,i,ctx in num_items(d['question']):
   tr_ctx.append(ctx); tr_y.append(1 if any(abs(x-v)<1e-9 for x in lv) else 0)
 print('numuse rows',len(tr_ctx),'pos',sum(tr_y),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,1),sublinear_tf=True,min_df=2,max_features=20000)
 Xc=vec.fit_transform(tr_ctx)
 numf=np.array([feat(i,v,ctx,[v for v,_,_ in num_items('')]) for i,(v,_,ctx) in enumerate([])]) if False else None
 # 数值特征分开：重新遍历，保持与 tr_ctx 对齐
 nf=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  if not last_expr(d['answer']): continue
  ns=[v for v,_,_ in num_items(d['question'])]
  for i,(v,idx,ctx) in enumerate(num_items(d['question'])):
   nf.append(feat(i,v,ctx,ns))
 X=np.hstack([Xc.toarray(),np.array(nf)])
 clf=LogisticRegression(max_iter=400,class_weight='balanced').fit(X,np.array(tr_y))
 # 2) 候选特征：每题 p_i 预计算
 def pvec(q):
  items=num_items(q); ns=[v for v,_,_ in items]
  if not items: return {}
  Fc=vec.transform([c for _,_,c in items]).toarray()
  Fn=np.array([feat(i,v,ctx,ns) for i,(v,_,ctx) in enumerate(items)])
  P=clf.predict_proba(np.hstack([Fc,Fn]))[:,1]
  return {round(v,6):float(p) for (v,_,_),p in zip(items,P)}
 def ll(q,P,e):
  lv=leaves(e); qs=set(round(x,6) for x in dp.numbers(q))
  s=0.0
  for v in qs:
   p=min(max(P.get(v,0.5),1e-4),1-1e-4)
   s+= math.log(p) if v in lv else math.log(1-p)
  return s
 def build(rows):
  X=[];Y=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   P=pvec(q)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)+[ll(q,P,e)]); Y.append(1 if abs(v-g)<1e-6 else 0)
  return np.array(X),np.array(Y)
 def load(p):
  out=[]
  for l in open(p):
   try: d=json.loads(l)
   except: continue
   m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
   if m: out.append((d['question'],float(m.group(1).replace(',',''))))
  return out
 X,Y=build(load(a.train)); print('rows',len(X),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0;okll=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   P=pvec(q)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns)+[ll(q,P,e)] for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
   # 纯 LL 排序（无 ML）
   best=max(cs,key=lambda c: ll(q,P,c[1]))
   okll+=abs(best[0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'ll_only':okll,'oracle':orc}),flush=True)
if __name__=='__main__': main()
