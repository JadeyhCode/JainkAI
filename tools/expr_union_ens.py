#!/usr/bin/env python3
"""v0.16a 并集候选池（DP + bag 符号程序）+ feats2 集成 rerank。
bag 候选带来源标签（方法名）作为特征。train+dev 训练，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

BAGKEYS=['g','r','c','p','role','sem','ilp','sum','sub','prod','ratio','max','min','pair','diff','sp','mul']

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def bag_feats(q,v,bagmap):
 d=bagmap.get(q,{})
 flags=[1.0 if (k in d and abs(d[k]-v)<1e-6) else 0.0 for k in BAGKEYS]
 return flags+[float(any(abs(x-v)<1e-6 for x in d.values())), float(len(d))]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--bag',default='_bench/artifacts/bag_cands.json')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 bagmap=json.load(open(a.bag))
 def build(rows):
  X=[];Y=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   vals=dict(allv)
   for k,v in bagmap.get(q,{}).items():
    vals.setdefault(v, f'bag:{k}')
   for v,e in vals.items():
    if abs(v)>1e9: continue
    X.append(f2.feats2(q,v,e,ns)+bag_feats(q,v,bagmap)); Y.append(1 if abs(v-g)<1e-6 else 0)
  return np.array(X),np.array(Y)
 X,Y=build(load(a.train))
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   vals=dict(allv)
   for k,v in bagmap.get(q,{}).items(): vals.setdefault(v,f'bag:{k}')
   n+=1; orc+=any(abs(v-g)<1e-6 for v in vals)
   cs=[(v,e) for v,e in vals.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns)+bag_feats(q,v,bagmap) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
