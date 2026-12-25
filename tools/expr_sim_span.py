#!/usr/bin/env python3
"""v0.16a 数字共现/距离特征（干净协议）：
- 候选叶子在题干中位置的跨度（span）、相邻性、是否同一句；
- 叶子数字的“句子序号”差；
作为 feats2 的补充特征。train6000 训练，val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def num_positions(q):
 out=[]
 for m in re.finditer(r'\d[\d,]*(?:\.\d+)?',q):
  out.append((round(float(m.group(0).replace(',','')),6),m.start()))
 return out

def sent_index(q,pos):
 return q[:pos].count('.')+q[:pos].count('?')+q[:pos].count('\n')

def span_feats(q,e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*6
 lv=[]
 def rec(n):
  if isinstance(n,ast.Constant): lv.append(round(float(n.value),6))
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
  elif isinstance(n,ast.BinOp): rec(n.left); rec(n.right)
 rec(t)
 pos=num_positions(q)
 pp=[]
 for v in lv:
  hit=[p for x,p in pos if abs(x-v)<1e-9]
  pp.append(hit[0] if hit else -1)
 pp=[p for p in pp if p>=0]
 if len(pp)<2:
  return [0.0]*6
 pp_sorted=sorted(pp)
 spans=[pp_sorted[i+1]-pp_sorted[i] for i in range(len(pp_sorted)-1)]
 ss=sorted(sent_index(q,p) for p in pp)
 return [float(max(pp)-min(pp)), float(np.mean(spans)) if spans else 0.0,
         float(min(spans)) if spans else 0.0, float(max(spans)) if spans else 0.0,
         float(len(set(ss))), float(max(ss)-min(ss))]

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
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 def fv(q,v,e,ns):
  return f2.feats2(q,v,e,ns)+span_feats(q,e)
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([fv(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
