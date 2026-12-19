#!/usr/bin/env python3
"""v0.16a 过程监督：从 train worked traces 抽每一步的中间结果作为正样本，
训练 P(v 是该题的中间/最终量 | 题干特征, v 特征)。纯符号，不查 locked 答案。

与 expr_goldfeats 的区别：goldfeats 只把最终答案当正样本；这里把每一步的
结果都当正样本（过程监督），让模型学到“合理的中间量”长什么样。
"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')

def steps(answer):
 """返回 [(expr,result)] 列表。"""
 out=[]
 for m in re.finditer(r'<<([^>]+)=([^>]+)>>',answer):
  try: val=float(m.group(2).replace(',','').replace('$',''))
  except Exception: continue
  out.append((m.group(1),val))
 return out

def qfeats(q):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 low=q.lower()
 f=[float(len(ns)), float(len(set(ns)))]
 if ns:
  f+=[float(max(ns)),float(min(ns)),float(max(ns)==min(ns)),float(np.log1p(max(abs(x) for x in ns))),
      float(all(x==int(x) for x in ns)),float(sum(1 for x in ns if x<1)),float(sum(1 for x in ns if x==1))]
 else: f+=[0.0]*8
 f+=[1.0 if k in low else 0.0 for k in ['half','twice','double','third','quarter','dozen','pair','week','hour','minute','month','year','percent','%','per','each','total','left','remain','altogether','together','times','share','split','more than','less than','cost','price','sold','bought','paid','spent','how many','how much','how long']]
 f+=[float('$' in q),float('%' in q)]
 return f

def vfeats(q,v,ns):
 if not ns: return [0.0]*9
 return [float(v),float(abs(v)),float(np.log1p(abs(v))),float(v==int(v)),float(v>=0),
         float(v>max(ns)),float(v<min(ns)),float(any(abs(v-x)<1e-9 for x in ns)),
         v/max(1,max(ns))]

def train(path='/mnt/models/v19/gsm8k_train_steps.jsonl',qmap_path='/mnt/models/v19/gsm8k_train_steps.jsonl'):
 """从 steps 文件直接读（含 q/ctx/expr/result）。"""
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  q=d.get('q',''); v=d.get('result')
  if not q or v is None: continue
  ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  if not ns: continue
  f=qfeats(q)+vfeats(q,float(v),ns)
  X.append(f); Y.append(1)
  # 负样本：从同题数字随机生成的非中间值
  import random
  rng=random.Random(hash(q)%100000)
  for _ in range(2):
   a,b=rng.choice(ns),rng.choice(ns)
   nv=rng.choice([a+b,a-b,a*b,a/b if b else None])
   if nv is None or abs(nv)>1e9: continue
   X.append(qfeats(q)+vfeats(q,float(nv),ns)); Y.append(0)
 return np.array(X),np.array(Y)

class ProcessModel:
 def __init__(self,path='/mnt/models/v19/gsm8k_train_steps.jsonl'):
  from sklearn.ensemble import HistGradientBoostingClassifier
  X,Y=train(path)
  self.c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=5,random_state=1)
  self.c.fit(X,Y)
  self._cache={}
 def batch(self,q,vals):
  if q in self._cache:
   cache=self._cache[q]
   return np.array([cache.get(round(v,6),0.0) for v in vals])
  ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  if not ns:
   self._cache[q]={}; return np.zeros(len(vals))
  F=[qfeats(q)+vfeats(q,v,ns) for v in vals]
  P=self.c.predict_proba(np.array(F))[:,1]
  self._cache[q]={round(v,6):float(p) for v,p in zip(vals,P)}
  return P

if __name__=='__main__':
 m=ProcessModel()
 print('trained')
