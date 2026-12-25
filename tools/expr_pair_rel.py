#!/usr/bin/env python3
"""v0.16a 数字对相关性特征（目标 B：从 worked trace 学 数字→关系）：
从 19k trace 的 step 中提取同一步的两个题干数字对作为正例；
训练 TF-IDF 数字对局部上下文 + 结构特征 → 分类器 P(pair related)。
候选表达式：其内部节点涉及的数字对，取 P 的平均/最小/最大值作为特征。
train6000 训练，val/locked 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

def num_spans(q):
 return [(m.start(),m.end(),round(float(m.group(0).replace(',','')),6)) for m in re.finditer(r'\d[\d,]*(?:\.\d+)?',q)]

def pair_text(q,i,j):
 sp=num_spans(q)
 if i>=len(sp) or j>=len(sp): return ''
 a=min(sp[i][0],sp[j][0]); b=max(sp[i][1],sp[j][1])
 ctx=q[max(0,a-40):min(len(q),b+40)].lower()
 return ' '.join(re.findall(r'[a-z]+',ctx))

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 qtext={v:k for k,v in qmap.items()}
 pairset=collections.defaultdict(set)
 for l in open('/mnt/models/v19/gsm8k_train_graph.jsonl'):
  try: d=json.loads(l)
  except: continue
  if d['op'] not in '+-*/': continue
  qs=[round(float(v),6) for v,src in d['operands'] if src=='question']
  if len(qs)==2: pairset[d['qid']].add(tuple(sorted(qs)))
 # 训练数字对分类器
 tr_txt=[];tr_y=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  q=d['question']; qid=qtext.get(q)
  if qid is None or qid not in pairset: continue
  ns=[v for _,_,v in num_spans(q)]
  for i in range(len(ns)):
   for j in range(i+1,len(ns)):
    p=tuple(sorted((ns[i],ns[j])))
    tr_txt.append(pair_text(q,i,j)); tr_y.append(1 if p in pairset[qid] else 0)
 print('pair rows',len(tr_txt),'pos',sum(tr_y),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,1),sublinear_tf=True,min_df=2,max_features=20000)
 Xt=vec.fit_transform(tr_txt)
 clf=LogisticRegression(max_iter=300,class_weight='balanced').fit(Xt,np.array(tr_y))
 print('pair classifier trained',flush=True)
 # 候选特征：每题预计算所有数字对概率（避免每候选重复）
 PAIR_CACHE={}
 def qpair_probs(q):
  if q in PAIR_CACHE: return PAIR_CACHE[q]
  sp=num_spans(q); ns=[v for _,_,v in sp]
  m={}
  texts=[]; keys=[]
  for i in range(len(ns)):
   for j in range(i+1,len(ns)):
    keys.append((ns[i],ns[j])); texts.append(pair_text(q,i,j))
  if texts:
   P=clf.predict_proba(vec.transform(texts))[:,1]
   for k,pp in zip(keys,P): m[tuple(sorted(k))]=float(pp)
  PAIR_CACHE[q]=m
  return m
 def cand_feats(q,e):
  m=qpair_probs(q)
  probs=[]
  def rec(n):
   if isinstance(n,ast.Constant): return {round(float(n.value),6)}
   if isinstance(n,ast.UnaryOp): return rec(n.operand)
   if isinstance(n,ast.BinOp):
    a=rec(n.left); b=rec(n.right)
    for x in a:
     for y in b:
      if abs(x-y)<1e-9: continue
      k=tuple(sorted((x,y)))
      if k in m: probs.append(m[k])
    return a|b
   return set()
  rec(ast.parse(e,mode='eval').body)
  if not probs: return [0.0,0.0,0.0,0.0]
  return [float(np.mean(probs)),float(np.max(probs)),float(np.min(probs)),float(len(probs))]
 def load(p):
  out=[]
  for l in open(p):
   try: d=json.loads(l)
   except: continue
   m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
   if m: out.append((d['question'],float(m.group(1).replace(',',''))))
  return out
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)+cand_feats(q,e)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns)+cand_feats(q,e) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
