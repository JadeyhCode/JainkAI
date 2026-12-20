#!/usr/bin/env python3
"""v0.16a 正确的 stacking（OOF 元学习）：
1) 把 train6000 切 3 折，每折用其余 2 折训练 feats2 HistGB，对留出折预测概率 → OOF 概率；
2) 用 OOF 概率 + 结构元特征训练元模型（HistGB 小模型），元训练数据来自 train6000 自身；
3) 测试时：基模型用全 train6000 训练（复现已存 probs_clean dump），元模型给最终分。
val/locked 只验收，不参与任何训练。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def meta_feats(q,v,e,ns,p):
 lv=leaves(e); lvs=set(round(x,6) for x in lv); qs=set(round(x,6) for x in ns)
 return [p, float(v==int(v)), float(v>=0), float(any(abs(v-x)<1e-9 for x in ns)),
         float(v>max(ns)) if ns else 0.0, v/max(1,max(ns)) if ns else 0.0,
         float(sum(e.count(o) for o in '+-*/')), float(len(lv)), float(len(lvs)),
         float(lvs>=qs) if qs else 0.0, float(len(lvs&qs)), float(len(lvs-qs)),
         float(e.count('+')), float(e.count('-')), float(e.count('*')), float(e.count('/')),
         float(abs(v)<1e-9), float(abs(v-round(v))<1e-9)]

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def rows_of(q,g):
 ns=dp.numbers(q); allv=dp.enum(ns,4)
 out=[]
 for v,e in allv.items():
  if abs(v)>1e9: continue
  out.append((v,e,1 if abs(v-g)<1e-6 else 0))
 return ns,out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--folds',type=int,default=3)
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 data=load(a.train)
 print('train questions',len(data),flush=True)
 # 预计算所有行特征（1.2M×56 float32 ~ 270MB ok）
 feats=[];y=[];qidx=[]
 for qi,(q,g) in enumerate(data):
  ns,rs=rows_of(q,g)
  for v,e,lab in rs:
   feats.append(f2.feats2(q,v,e,ns)); y.append(lab); qidx.append(qi)
 X=np.array(feats,dtype=np.float32); Y=np.array(y); Q=np.array(qidx)
 print('rows',X.shape,flush=True)
 rng=np.random.RandomState(a.seed)
 fold=np.zeros(len(data),dtype=int); fold[rng.permutation(len(data))]=np.arange(len(data))%a.folds
 oof=np.zeros(len(X),dtype=np.float64)
 for k in range(a.folds):
  tr=fold[Q]!=k; te=fold[Q]==k
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed+k)
  c.fit(X[tr],Y[tr])
  oof[te]=c.predict_proba(X[te])[:,1]
  print('fold',k,'train',tr.sum(),'test',te.sum(),flush=True)
 # 元特征
 M=[];MY=[]
 for i,qi in enumerate(Q):
  q,g=data[qi]; ns=dp.numbers(q)
  # 需要表达式：从预计算重建代价高——改为按题缓存
  pass
 # 重建表达式以计算元特征
 M=[];MY=[]
 # 按题分组行索引
 byq={}
 for i,qi in enumerate(Q): byq.setdefault(qi,[]).append(i)
 for qi,idxs in byq.items():
  q,g=data[qi]; ns=dp.numbers(q); allv=dp.enum(ns,4)
  rs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  # 注意：X 行的顺序与 rs 顺序一致（rows_of 遍历 allv 相同顺序）
  for j,(v,e) in enumerate(rs):
   i=idxs[j]
   M.append(meta_feats(q,v,e,ns,float(oof[i]))); MY.append(Y[i])
 M=np.array(M); MY=np.array(MY)
 print('meta rows',M.shape,'pos',MY.sum(),flush=True)
 meta=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=4,random_state=1).fit(M,MY)
 # 基模型：全 train6000 训练
 base=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed).fit(X,Y)
 # 测试
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;okb=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   rs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   if not rs: continue
   F=np.array([f2.feats2(q,v,e,ns) for v,e in rs])
   p=base.predict_proba(F)[:,1]
   Mq=np.array([meta_feats(q,v,e,ns,float(pp)) for (v,e),pp in zip(rs,p)])
   pm=meta.predict_proba(Mq)[:,1]
   ok+=abs(rs[int(np.argmax(pm))][0]-g)<1e-6
   okb+=abs(rs[int(np.argmax(p))][0]-g)<1e-6
   n+=1
  print(json.dumps({'set':name,'n':n,'meta':ok,'base':okb}),flush=True)
if __name__=='__main__': main()
