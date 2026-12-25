#!/usr/bin/env python3
"""v0.16a DP + worked-trace 程序候选并集 + feats2 集成 rerank。
程序候选来自 train 轨迹执行（与本题数字个数相同的相似题），带来源标记特征。
train6000_clean 训练，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_program_exec as pe
from sklearn.ensemble import HistGradientBoostingClassifier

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
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--prog-k',type=int,default=20)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 pm=pe.ProgramModel(k=a.prog_k)
 def pool(q):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  vals={v:(e,0.0) for v,e in allv.items()}
  for v in pm.candidates(q):
   if v not in vals: vals[v]=('prog',1.0)
  return ns,vals
 def fv(q,v,e,ns,isprog):
  return f2.feats2(q,v,e,ns)+[isprog]
 X=[];Y=[]
 for q,g in load(a.train):
  ns,vals=pool(q)
  for v,(e,ip) in vals.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns,ip)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns,vals=pool(q)
   if not vals: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in vals)
   cs=[(v,e,ip) for v,(e,ip) in vals.items() if abs(v)<1e9]
   F=np.array([fv(q,v,e,ns,ip) for v,e,ip in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
