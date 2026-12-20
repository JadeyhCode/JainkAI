#!/usr/bin/env python3
"""v0.16a listwise 条件 logit（softmax over candidates）：
对每题候选池 c_i，P(i|q)=exp(w·x_i)/Σ_j exp(w·x_j)，最大化 gold 候选的似然。
与逐候选二元分类不同：直接优化“选对”的目标。线性模型（参数=特征维数），训练快。
train+dev 训练，val 选正则，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def build_groups(rows,max_n=4):
 """返回 [(X (m,d), gold_idx)] 列表。"""
 out=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  gi=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  if not gi: continue
  X=np.array([f2.feats2(q,v,e,ns) for v,e in cs],dtype=np.float32)
  out.append((X,gi[0]))
 return out

def train(groups,iters=300,lr=0.05,reg=1e-4,seed=1):
 d=groups[0][0].shape[1]
 w=np.zeros(d,dtype=np.float32)
 m=np.zeros(d,dtype=np.float32); v=np.zeros(d,dtype=np.float32)
 b1,b2,eps=0.9,0.999,1e-8
 rng=np.random.RandomState(seed)
 idx=np.arange(len(groups))
 for it in range(1,iters+1):
  rng.shuffle(idx)
  g=0.0
  for k in idx:
   X,gi=groups[k]
   z=X@w; z-=z.max(); p=np.exp(z); p/=p.sum()
   g+= (p[:,None]*X).sum(0) - X[gi]
   g+= reg*w
  g/=len(idx)
  m=b1*m+(1-b1)*g; v=b2*v+(1-b2)*(g*g)
  mhat=m/(1-b1**it); vhat=v/(1-b2**it)
  w-=lr*mhat/(np.sqrt(vhat)+eps)
 return w

def predict(w,rows,max_n=4):
 ok=0;n=0;orc=0
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  X=np.array([f2.feats2(q,v,e,ns) for v,e in cs],dtype=np.float32)
  v=cs[int(np.argmax(X@w))][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--iters',type=int,default=300)
 ap.add_argument('--lr',type=float,default=0.05)
 ap.add_argument('--reg',type=float,default=1e-4)
 a=ap.parse_args()
 tr=build_groups(load(a.train),a.max_n)
 print('groups',len(tr),'dim',tr[0][0].shape[1],file=sys.stderr)
 w=train(tr,a.iters,a.lr,a.reg)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=predict(w,load(path),a.max_n)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
 np.save('/tmp/listwise_w.npy',w)
if __name__=='__main__': main()
