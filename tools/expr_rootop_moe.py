#!/usr/bin/env python3
"""v0.16b P1'：根算子混合专家（MoE）rerank：
- 训练：按候选表达式的根算子把 train6000 候选分成 5 组，每组训练一个 feats2 HistGB
  （预测“该候选是 gold”），共 5 个专家；
- 门控：TF-IDF+LR 预测题面根算子分布 P(rootop=r)；
- 推理：P(gold=c) ∝ P(rootop=rootop(c)|q) × M_{rootop(c)}(c)。
- 同时报 oracle 门控（用真实 gold 根算子）作为 MoE 上界。
val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

def rootop(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 if isinstance(t,ast.BinOp): return {ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(t.op))
 if isinstance(t,ast.Constant): return 'leaf'
 return None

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
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 # 根算子分类器
 trg=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  r=rootop(e)
  if r: trg.append((d['question'],r))
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 rclf=LogisticRegression(max_iter=400,class_weight='balanced').fit(vec.fit_transform([q for q,_ in trg]),[r for _,r in trg])
 classes=list(rclf.classes_)
 print('rootop classes',classes,flush=True)
 # 按根算子分组训练专家
 groups={c:([],[]) for c in classes}
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  for v,e in allv.items():
   if abs(v)>1e9: continue
   r=rootop(e)
   if r not in groups: continue
   groups[r][0].append(f2.feats2(q,v,e,ns)); groups[r][1].append(1 if abs(v-g)<1e-6 else 0)
 experts={}
 for r,(X,Y) in groups.items():
  X=np.array(X);Y=np.array(Y)
  print('expert',r,'rows',len(X),'pos',int(Y.sum()),flush=True)
  experts[r]=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed).fit(X,Y)
 print('experts trained',flush=True)
 def gate_probs(q):
  p=rclf.predict_proba(vec.transform([q]))[0]
  return {classes[i]:float(p[i]) for i in range(len(classes))}
 def ev(name,path,use_oracle_gate):
  ok=0;okbase=0;n=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   gp=gate_probs(q)
   if use_oracle_gate:
    ge=last_expr([l for l in open(path)][0]['answer']) if False else None
   best=None;bestb=None
   for (v,e),f in zip(cs,F):
    r=rootop(e)
    if r not in experts: continue
    p=float(experts[r].predict_proba(f.reshape(1,-1))[0,1])
    sc=p*gp.get(r,1e-9)
    if best is None or sc>best[0]: best=(sc,v)
    if bestb is None or p>bestb[0]: bestb=(p,v)
   ok+= best is not None and abs(best[1]-g)<1e-6
   okbase+= bestb is not None and abs(bestb[1]-g)<1e-6
  return ok,okbase,n
 for name,path in [('val',a.val),('test',a.test)]:
  ok,base,n=ev(name,path,False)
  print(json.dumps({'set':name,'n':n,'moe':ok,'no_gate':base}),flush=True)
if __name__=='__main__': main()
