#!/usr/bin/env python3
"""v0.16a 模型多样性集成：feats2 上 HistGB(3 种子) + RandomForest + ExtraTrees，
概率平均。train(+dev) 训练，val 选混合权重，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier, RandomForestClassifier, ExtraTreesClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def build(data,max_n):
 X=[];Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def proba_all(models,X):
 out=[]
 for kind,c in models:
  p=c.predict_proba(X)[:,1]
  out.append(p)
 return np.array(out)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--trees',type=int,default=200)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_n)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 models=[]
 for s in seeds:
  models.append(('hgb',HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y)))
 models.append(('rf',RandomForestClassifier(n_estimators=a.trees,max_depth=16,min_samples_leaf=5,n_jobs=4,random_state=1).fit(X,Y)))
 models.append(('et',ExtraTreesClassifier(n_estimators=a.trees,max_depth=18,min_samples_leaf=5,n_jobs=4,random_state=1).fit(X,Y)))
 print('models',[k for k,_ in models],file=sys.stderr)
 def prep(rows):
  out=[]
  for q,g in rows:
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   P=proba_all(models,F)  # (m_models, m_cands)
   out.append((q,g,cs,P))
  return out
 val=prep(load(a.val)); test=prep(load(a.test))
 # weights: hgb平均, rf, et
 for wname,w in [('hgb_only',(1,0,0)),('equal',(1/3,1/3,1/3)),('hgb_rf',(0.5,0.5,0)),('hgb_et',(0.5,0,0.5)),('rf_only',(0,1,0)),('et_only',(0,0,1))]:
  def pick(cs,P):
   nh=len(seeds)
   ph=P[:nh].mean(0); pr=P[nh]; pe=P[nh+1]
   return (1-w[0]-w[1]-w[2])*0 + w[0]*ph + w[1]*pr + w[2]*pe
  for name,rows in [('val',val),('test',test)]:
   ok=0;n=0
   for q,g,cs,P in rows:
    p=pick(cs,P); v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6; n+=1
   print(json.dumps({'set':name,'w':wname,'single':ok,'n':n}))
if __name__=='__main__': main()
