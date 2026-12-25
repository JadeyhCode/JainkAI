#!/usr/bin/env python3
"""v0.16a 逐数字角色特征（步骤级自监督）：
从 19k worked trace（gsm8k_train_graph.jsonl）学每个题干数字参与的外层算子
（+/-/*//，由该数字作为操作数的步骤 op 投票），得到逐数字角色标签；
训练分类器：数字局部上下文（前后 5 词 TF-IDF）+ 数值/位置特征 → 4 个算子概率。
候选 rerank：每个叶子数字按其实际父算子取预测概率，聚合为匹配特征。
train6000 训练（题目与 trace 通过 steps_all 文本映射），val/locked 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
OPLIST=['+','-','*','/']
STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def num_contexts(q):
 """每个数字的局部词窗口 + 位置特征。"""
 out=[]
 for m in re.finditer(r'\d[\d,]*(?:\.\d+)?',q):
  v=float(m.group(0).replace(',',''))
  a=max(0,m.start()-40); b=min(len(q),m.end()+40)
  ctx=q[a:b].lower()
  words=[w for w in re.findall(r'[a-z]+',ctx) if w not in STOP]
  out.append((v,' '.join(words),m.start()/max(1,len(q)),len(nums(q))))
 return out

def cand_leaf_ops(e):
 d=collections.defaultdict(list)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return d
 def rec(n,parent):
  if isinstance(n,ast.Constant): d[round(float(n.value),6)].append(parent); return
  if isinstance(n,ast.UnaryOp): rec(n.operand,parent); return
  if isinstance(n,ast.BinOp):
   o=OPS.get(type(n.op),'?'); rec(n.left,o); rec(n.right,o); return
 rec(t,'final')
 return d

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 # --- 1) 逐数字角色标签
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 qtext={v:k for k,v in qmap.items()}
 graph=collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
 for l in open('/mnt/models/v19/gsm8k_train_graph.jsonl'):
  try: d=json.loads(l)
  except: continue
  for v,src in d['operands']:
   if src=='question':
    graph[d['qid']][round(float(v),6)][d['op']]+=1
 # --- 2) 训练角色分类器（数字上下文 → 4 算子概率）
 tr=[];lab=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  q=d['question']; qid=qtext.get(q)
  if qid is None or qid not in graph: continue
  for v,ctx,pos,tot in num_contexts(q):
   ops=graph[qid].get(round(v,6))
   if not ops: continue
   dom=ops.most_common(1)[0][0]
   if dom not in OPLIST: continue
   tr.append(ctx); lab.append(OPLIST.index(dom))
 print('numrole train rows',len(tr),collections.Counter(lab),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2,max_features=30000)
 Xt=vec.fit_transform(tr)
 roleclf=LogisticRegression(max_iter=300,class_weight='balanced').fit(Xt,np.array(lab))
 # --- 3) 候选特征
 def role_feats(q,ns,e):
  probs=[]
  for v,ctx,pos,tot in num_contexts(q):
   p=roleclf.predict_proba(vec.transform([ctx]))[0]
   probs.append((round(v,6),p))
  d=cand_leaf_ops(e)
  vals=[]
  for v,ops in d.items():
   hit=[p for x,p in probs if abs(x-v)<1e-9]
   if not hit: vals.append([0.0]*4); continue
   p=hit[0]
   # 叶子参与的算子对应概率的均值
   vals.append([float(np.mean([p[OPLIST.index(o)] for o in ops if o in OPLIST])) if any(o in OPLIST for o in ops) else 0.0]+[float(p[i]) for i in range(4)])
  if not vals: return [0.0]*12
  A=np.array(vals)
  return [float(A[:,0].mean()),float(A[:,0].max()),float(A[:,0].min())]+[float(A[:,i].mean()) for i in range(1,5)]+[float((A[:,0]>0.5).sum()),float(len(A)),float(A[:,0].sum())]
 def build(rows):
  X=[];Y=[]
  for q,g in rows:
   ns=nums(q); allv=dp.enum(ns,4)
   if not allv: continue
   # 预计算每题数字概率（避免每个候选重复算）
   probs=[]
   for v,ctx,pos,tot in num_contexts(q):
    p=roleclf.predict_proba(vec.transform([ctx]))[0]
    probs.append((round(v,6),p))
   for v,e in allv.items():
    if abs(v)>1e9: continue
    d=cand_leaf_ops(e)
    vals=[]
    for lv,ops in d.items():
     hit=[p for x,p in probs if abs(x-lv)<1e-9]
     if not hit: vals.append([0.0]*4); continue
     p=hit[0]
     vals.append([float(np.mean([p[OPLIST.index(o)] for o in ops if o in OPLIST])) if any(o in OPLIST for o in ops) else 0.0]+[float(p[i]) for i in range(4)])
    if vals:
     A=np.array(vals)
     rf=[float(A[:,0].mean()),float(A[:,0].max()),float(A[:,0].min())]+[float(A[:,i].mean()) for i in range(1,5)]+[float((A[:,0]>0.5).sum()),float(len(A)),float(A[:,0].sum())]
    else:
     rf=[0.0]*12
    X.append(f2.feats2(q,v,e,ns)+rf); Y.append(1 if abs(v-g)<1e-6 else 0)
  return np.array(X),np.array(Y)
 def load(p):
  out=[]
  for l in open(p):
   try: d=json.loads(l)
   except: continue
   m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
   if m: out.append((d['question'],float(m.group(1).replace(',',''))))
  return out
 X,Y=build(load(a.train)); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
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
   probs=[]
   for v,ctx,pos,tot in num_contexts(q):
    p=roleclf.predict_proba(vec.transform([ctx]))[0]
    probs.append((round(v,6),p))
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=[]
   for v,e in cs:
    d=cand_leaf_ops(e); vals=[]
    for lv,ops in d.items():
     hit=[p for x,p in probs if abs(x-lv)<1e-9]
     if not hit: vals.append([0.0]*4); continue
     p=hit[0]
     vals.append([float(np.mean([p[OPLIST.index(o)] for o in ops if o in OPLIST])) if any(o in OPLIST for o in ops) else 0.0]+[float(p[i]) for i in range(4)])
    if vals:
     A=np.array(vals); rf=[float(A[:,0].mean()),float(A[:,0].max()),float(A[:,0].min())]+[float(A[:,i].mean()) for i in range(1,5)]+[float((A[:,0]>0.5).sum()),float(len(A)),float(A[:,0].sum())]
    else: rf=[0.0]*12
    F.append(f2.feats2(q,v,e,ns)+rf)
   F=np.array(F)
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
