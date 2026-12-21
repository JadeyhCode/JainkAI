#!/usr/bin/env python3
"""v0.16b：用 link_frames 的单位标注（未知率 4.6–5.3%）跑单位违规特征 rerank（干净协议）。
train6000 训练 3 种子 feats2 HistGB，val/locked 只验收；与基线（无单位特征）对比。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_units as eu, link_frames as lf
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def nu_of(q,frames):
 out=[]
 for x in frames:
  out.append((x['v'],x['unit'],0))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 Ltr=lf.load_links('/mnt/models/v16a/train_links.jsonl')
 Lva=lf.load_links('/mnt/models/v16a/dev_links.jsonl')
 Lte=lf.load_links('/mnt/models/v16a/locked_links.jsonl')
 def fv(q,v,e,ns,links,use_unit):
  if use_unit:
   fr=lf.frames_from_links(q,links.get(q,[]))
   return f2.feats2(q,v,e,ns)+eu.unit_feats(q,e,nu_of(q,fr))
  return f2.feats2(q,v,e,ns)
 X=[];Y=[];Xb=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns,Ltr,True)); Xb.append(fv(q,v,e,ns,Ltr,False)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Xb=np.array(Xb);Y=np.array(Y); print('rows',len(X),flush=True)
 for name,path,links in [('val',a.val,Lva),('test',a.test,Lte)]:
  cache=[]
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   cache.append((q,g,cs,np.array([fv(q,v,e,ns,links,True) for v,e in cs]),np.array([fv(q,v,e,ns,links,False) for v,e in cs])))
  for tag,XX,idx in [('unit_frames',X,3),('base',Xb,4)]:
   clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(XX,Y) for s in seeds]
   ok=0
   for item in cache:
    q,g,cs,Fu,Fb=item; FF=item[idx]
    p=np.mean([c.predict_proba(FF)[:,1] for c in clfs],axis=0)
    ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
   print(name,tag,ok,flush=True)
if __name__=='__main__': main()
