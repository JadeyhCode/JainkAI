#!/usr/bin/env python3
"""v0.16a 词×算子交互线性模型：
候选表达式的二值签名（含 + - * /、多步、整数中间量、是否题干数字…）与题干词的交互特征
（"题干出现 left" × "候选含 -"），让模型直接学“什么词偏好什么算子”。
稀疏线性模型（逻辑回归），train6000_clean 训练（负样本子采样），val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
from scipy import sparse
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.linear_model import LogisticRegression
from sklearn.feature_extraction.text import CountVectorizer

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def sig(e,v,ns):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0]*12
 ops={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
 fl=[]
 def rec(n):
  if isinstance(n,ast.BinOp):
   fl.append(ops.get(type(n.op),'?')); rec(n.left); rec(n.right)
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
 rec(t)
 s=[float('+' in fl),float('-' in fl),float('*' in fl),float('/' in fl),
    float(len(fl)>=2),float(len(fl)>=3),float(len(fl)==1),
    float(abs(v-round(v))<1e-9),float(v>=0),float(any(abs(v-x)<1e-9 for x in ns)),
    float(v==0),float(v>max(ns)) if ns else 0.0]
 return s

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--neg-cap',type=int,default=20)
 ap.add_argument('--vocab',type=int,default=300)
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 # vocab from train questions
 cv=CountVectorizer(lowercase=True,stop_words='english',max_features=a.vocab,binary=True,ngram_range=(1,1))
 train_rows=load(a.train)
 cv.fit([q for q,_ in train_rows])
 print('vocab',len(cv.vocabulary_),file=sys.stderr)
 rng=np.random.RandomState(a.seed)
 def make(rows,subsample):
  Q=[];S=[];Y=[];NUM=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   if not cs: continue
   pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
   neg=[i for i in range(len(cs)) if i not in pos]
   if subsample and len(neg)>a.neg_cap: neg=list(rng.choice(neg,size=a.neg_cap,replace=False))
   for i in pos+neg:
    v,e=cs[i]; Q.append(q); S.append(sig(e,v,ns)); Y.append(1 if i in pos else 0)
    NUM.append(f2.feats2(q,v,e,ns))
  return Q,S,Y,NUM
 Q,S,Y,NUM=make(train_rows,True)
 print('rows',len(Y),'pos',sum(Y),file=sys.stderr)
 T=cv.transform(Q)  # (n, vocab) sparse
 Sig=np.array(S)     # (n, 12)
 # 交互：token × sig
 blocks=[T.multiply(sparse.csr_matrix(Sig[:,j:j+1])) for j in range(Sig.shape[1])]
 X=sparse.hstack(blocks+[sparse.csr_matrix(Sig), sparse.csr_matrix(np.array(NUM))]).tocsr()
 print('X',X.shape,X.nnz,file=sys.stderr)
 clf=LogisticRegression(C=0.5,max_iter=300,n_jobs=4).fit(X,np.array(Y))
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   if not cs: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v,e in cs)
   Tq=cv.transform([q]*len(cs))
   Sq=np.array([sig(e,v,ns) for v,e in cs])
   Fq=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   blocks=[Tq.multiply(sparse.csr_matrix(Sq[:,j:j+1])) for j in range(Sq.shape[1])]
   Xq=sparse.hstack(blocks+[sparse.csr_matrix(Sq), sparse.csr_matrix(Fq)]).tocsr()
   p=clf.predict_proba(Xq)[:,1]
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
