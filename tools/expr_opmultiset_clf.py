#!/usr/bin/env python3
"""v0.16a 算子多重集分类器：
gold 表达式的算子多重集只有 37 类（top5 覆盖 93%）——它是“题目的运算结构”的强先验。
训练 TF-IDF+LR 多类分类器预测 op-multiset（train6000 gold 终式），
推理时用 log p(multiset(candidate)) 作为 rerank 特征与 feats2 概率融合（权重 w 在 val 选）。
train 学，val 选 w，locked 只验收。"""
import argparse,ast,json,re,sys,collections,math,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}

def opmulti(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return ()
 c=collections.Counter()
 def rec(n):
  if isinstance(n,ast.BinOp):
   c[OPS.get(type(n.op),'?')]+=1; rec(n.left); rec(n.right)
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
 rec(t)
 return tuple(sorted(c.items()))

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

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
 a=ap.parse_args()
 # 1) 训练 op-multiset 分类器
 tr=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  m=opmulti(e)
  if m: tr.append((d['question'],m))
 cnt=collections.Counter(m for _,m in tr)
 keep={m for m,n in cnt.items() if n>=5}
 tr=[(q,m) for q,m in tr if m in keep]
 classes=sorted(keep); cidx={m:i for i,m in enumerate(classes)}
 print('multiset classes',len(classes),'rows',len(tr),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 X=vec.fit_transform([q for q,_ in tr])
 clf=LogisticRegression(max_iter=300,class_weight='balanced').fit(X,[cidx[m] for _,m in tr])
 # 2) 每题预测 multiset 概率
 def mprobs(q):
  p=clf.predict_proba(vec.transform([q]))[0]
  return {classes[i]:float(p[i]) for i in range(len(classes))}
 def mfeat(q,e,mp):
  m=opmulti(e)
  return [mp.get(m,0.0), math.log(mp.get(m,1e-9)), float(m in mp)]
 # 3) feats2 模型（train+dev 3 种子）
 Xr=[];Yr=[]
 for q,g in load('/mnt/models/v16a/train_dev_full.jsonl'):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   Xr.append(f2.feats2(q,v,e,ns)); Yr.append(1 if abs(v-g)<1e-6 else 0)
 Xr=np.array(Xr);Yr=np.array(Yr)
 clfs=[]
 for s in [1,2,3]:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(Xr,Yr); clfs.append(c)
 print('rerank model trained',len(Xr),flush=True)
 def evalw(name,path,w):
  ok=0;n=0;orc=0;okbase=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   mp=mprobs(q)
   sc=[math.log(max(pp,1e-9))+w*math.log(max(mp.get(opmulti(e),1e-9),1e-9)) for (v,e),pp in zip(cs,p)]
   ok+=abs(cs[int(np.argmax(sc))][0]-g)<1e-6
   okbase+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  return ok,n,orc,okbase
 best=None
 for w in (0.0,0.2,0.5,1.0,2.0,3.0,5.0):
  ok,n,orc,base=evalw('val',a.val,w)
  print('val w',w,ok,'base',base,flush=True)
  if best is None or ok>best[1]: best=(w,ok)
 w=best[0]
 ok,n,orc,base=evalw('test',a.test,w)
 print(json.dumps({'val_best_w':w,'val_best':best[1],'locked':ok,'locked_base':base,'n':n,'oracle':orc}))
if __name__=='__main__': main()
