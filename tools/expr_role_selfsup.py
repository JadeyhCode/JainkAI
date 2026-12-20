#!/usr/bin/env python3
"""v0.16a 自监督角色特征：从 train 的 gold 表达式（worked trace 终式）提取
每个题干数字的“外层算子角色”（+/-/*//），训练题面→4 个算子使用二分类器；
推理时对每题预测一次算子使用概率，与候选实际算子使用情况做交互特征。
train 学，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np,collections
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
OPLIST=['+','-','*','/']

def cand_leaf_ops(e):
 d=collections.defaultdict(set)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return d
 def rec(n,parent):
  if isinstance(n,ast.Constant): d[round(float(n.value),6)].add(parent); return
  if isinstance(n,ast.UnaryOp): rec(n.operand,parent); return
  if isinstance(n,ast.BinOp):
   o=OPS.get(type(n.op),'?'); rec(n.left,o); rec(n.right,o); return
 rec(t,'final')
 return d

def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 # 1) 自监督标签：题级 4 维 op 使用向量
 rows=[]
 for l in open(a.train):
  d=json.loads(l)
  ms=re.findall(r'<<([^>]+)=[^>]+>>',d['answer'])
  if not ms: continue
  try: t=ast.parse(ms[-1],mode='eval').body
  except Exception: continue
  ops=set()
  def rec(n):
   if isinstance(n,ast.BinOp):
    ops.add(OPS.get(type(n.op),'?')); rec(n.left); rec(n.right)
   elif isinstance(n,ast.UnaryOp): rec(n.operand)
  rec(t)
  if ops: rows.append((d['question'],ops))
 print('role rows',len(rows),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 Xv=vec.fit_transform([q for q,_ in rows])
 Yop=np.array([[1.0 if o in ops else 0.0 for o in OPLIST] for _,ops in rows])
 print('pos',Yop.sum(0),file=sys.stderr)
 rolers=[LogisticRegression(max_iter=300,class_weight='balanced').fit(Xv,Yop[:,i]) for i in range(4)]

 def qprobs(q):
  p=vec.transform([q])
  return [float(c.predict_proba(p)[0,1]) for c in rolers]

 def rfeats(q,e,ns,probs):
  d=cand_leaf_ops(e)
  cop=[sum(1 for ops in d.values() if o in ops) for o in OPLIST]
  out=[]
  for i in range(4):
   out.append(probs[i]); out.append(float(cop[i]))
   out.append(probs[i]*cop[i])
  return out

 def build(rows_iter):
  X=[];Y=[]
  for q,g in rows_iter:
   ns=nums(q); allv=dp.enum(ns,4)
   if not allv: continue
   probs=qprobs(q)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)+rfeats(q,e,ns,probs)); Y.append(1 if abs(v-g)<1e-6 else 0)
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
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=nums(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   probs=qprobs(q)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns)+rfeats(q,e,ns,probs) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
