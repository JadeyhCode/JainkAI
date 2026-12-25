#!/usr/bin/env python3
"""v0.16a 多候选池预测导出：对每个池训练 1 个 feats2 模型（train+dev），
对 val/locked 每题导出 top-5 值及分数，供后续 stacking 分析。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_perm_ens as pe, expr_multiexpr as me
import expr_cue_pool as cp, expr_aug_ens as aug
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def pools():
 def dp4(q):
  ns=dp.numbers(q); return ns, dp.enum(ns,4)
 def dp5(q):
  ns=dp.numbers(q); return ns, dp.enum(ns,5)
 def perm4(q):
  ns=dp.numbers(q); return ns, pe.enum_perm(ns,4)
 def aug4(q):
  ns=dp.numbers(q); ex=aug.implicit_consts(q); a=dp.enum(ns+ex,min(4,len(ns)+len(ex))) if ns+ex else {}
  return ns, a
 def cue4(q):
  return dp.numbers(q), cp.pool(q,4)
 return {'dp4':dp4,'dp5':dp5,'perm4':perm4,'aug4':aug4,'cue4':cue4}

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--out',default='/tmp/stack_pred.json')
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 P=pools()
 top=cp.learn()
 models={}
 for name,fn in P.items():
  X=[];Y=[]
  for q,g in load(a.train):
   ns,allv=fn(q)
   for v,e in allv.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
  X=np.array(X);Y=np.array(Y); print(name,'rows',len(X),file=sys.stderr)
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed)
  c.fit(X,Y); models[name]=c
 out={'val':{},'test':{}}
 for sname,path in [('val',a.val),('test',a.test)]:
  for q,g in load(path):
   rec={'gold':g,'pools':{}}
   for name,fn in P.items():
    ns,allv=fn(q)
    cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
    if not cs: continue
    F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
    p=models[name].predict_proba(F)[:,1]
    order=np.argsort(-p)[:5]
    rec['pools'][name]=[[float(cs[i][0]),float(p[i])] for i in order]
   out[sname][q]=rec
 json.dump(out,open(a.out,'w'))
 print('saved',a.out,file=sys.stderr)
if __name__=='__main__': main()
