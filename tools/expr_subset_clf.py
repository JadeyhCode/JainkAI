#!/usr/bin/env python3
"""v0.16a 数字子集选择器：
候选表达式按其使用的题干数字子集分组；训练一个子集级分类器
（题干 TF-IDF + 子集结构特征 → 该子集是否含 gold），
推理时选 top 子集，再在该子集内选 top1 表达式。
train6000 训练，val 选阈值/模式，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp
from sklearn.feature_extraction.text import TfidfVectorizer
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

def sub_feats(S,ns):
 S=sorted(S)
 return [len(S),float(len(S)==1),float(len(S)==2),float(len(S)==3),float(len(S)==4),
         max(S) if S else 0, min(S) if S else 0, sum(S),
         float(max(ns) in S), float(len(S)==len(ns)),
         float(all(x>0 for x in S)), len(set(S)),
         sum(1 for x in S if x==int(x)),
         (max(S)/max(ns)) if S and ns and max(ns) else 0]

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def build_groups(q,allv):
 ns=dp.numbers(q); qs=set(round(x,6) for x in ns)
 subs={}
 for v,e in allv.items():
  if abs(v)>1e9: continue
  s=frozenset(leaves(e)&qs); subs.setdefault(s,[]).append((v,e))
 return ns,qs,subs

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--top-sub',type=int,default=3)
 a=ap.parse_args()
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2,max_features=5000)
 tr=load(a.train); vec.fit([q for q,_ in tr])
 X=[];Y=[]
 for q,g in tr:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  ns2,qs,subs=build_groups(q,allv)
  golds=[e for v,e in allv.items() if abs(v-g)<1e-9]
  if not golds: continue
  gsub=frozenset(leaves(golds[0])&qs)
  t=vec.transform([q]).toarray()[0][:200]
  for s in subs:
   X.append(sub_feats(s,ns2)+list(t)); Y.append(1 if s==gsub else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',sum(Y),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1).fit(X,Y)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-9 for v in allv)
   ns2,qs,subs=build_groups(q,allv)
   t=vec.transform([q]).toarray()[0][:200]
   keys=list(subs)
   F=np.array([sub_feats(s,ns2)+list(t) for s in keys])
   p=clf.predict_proba(F)[:,1]
   # 选 top 子集后，该子集内取所有候选值作为候选池（oracle 上限）或取第一个
   best=keys[int(np.argmax(p))]
   ok+=any(abs(v-g)<1e-9 for v,e in subs[best])
  print(json.dumps({'set':name,'n':n,'subset_oracle':ok,'oracle':orc}))
if __name__=='__main__': main()
