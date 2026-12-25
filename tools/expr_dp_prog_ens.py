#!/usr/bin/env python3
"""v0.16b P4：DP 候选 + worked-trace 程序候选并集 rerank（干净协议）。
候选池 = DP(max_n=4) 值 ∪ 程序候选值；特征 = feats2 + 是否程序候选 + 程序相似度 + 程序候选排名。
train6000 训练 3 种子 HistGB，val 只验收（不选超参），locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def load_prog(path):
 out={}
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  out[d['q']]=[(float(v),float(s)) for v,s in d['cands']]
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--prog',default='_bench/artifacts/prog_cands')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 p_tr=load_prog(a.prog+'/train.jsonl'); p_val=load_prog(a.prog+'/val.jsonl'); p_te=load_prog(a.prog+'/locked.jsonl')
 def pool(q,prog):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  vals={}
  for v,e in allv.items():
   if abs(v)>1e9: continue
   vals[round(v,6)]=(e,0.0,0.0)
  pc=prog.get(q,[])
  for rank,(v,s) in enumerate(pc):
   k=round(v,6)
   if k not in vals and abs(v)<1e9:
    vals[k]=('prog',float(s),float(rank))
  return ns,vals
 def fv(q,v,e,ns,isprog,sim,rank):
  if isprog=='prog':
   return f2.feats2(q,v,v if False else e,ns)+[1.0,sim,rank] if False else f2.feats2(q,v,e,ns)+[1.0,sim,rank]
  return f2.feats2(q,v,e,ns)+[0.0,0.0,0.0]
 X=[];Y=[]
 for q,g in load(a.train):
  ns,vals=pool(q,p_tr)
  for v,(e,sim,rank) in vals.items():
   ip='prog' if e=='prog' else 'dp'
   ee=('0' if e=='prog' else e)
   X.append(f2.feats2(q,v,ee,ns)+[1.0 if ip=='prog' else 0.0,sim,rank]); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path,prog in [('val',a.val,p_val),('test',a.test,p_te)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns,vals=pool(q,prog)
   if not vals: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in vals)
   cs=list(vals.items())
   F=np.array([f2.feats2(q,v,('0' if e=='prog' else e),ns)+[1.0 if e=='prog' else 0.0,sim,rank] for v,(e,sim,rank) in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
