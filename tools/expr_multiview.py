#!/usr/bin/env python3
"""v0.16a 多视图集成 rerank：baseline feats / feats2 / feats4 / feats5 各自训练，
概率平均（或多数投票）。不同视图共享同一候选池，只换特征。train/val 分开，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er, expr_feats2 as f2, expr_feats4 as f4, expr_feats5 as f5
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

VIEWS={
 'base': lambda q,v,e,ns,m: er.feats(q,v,e,ns),
 'f2': lambda q,v,e,ns,m: f2.feats2(q,v,e,ns),
 'f4': lambda q,v,e,ns,m: f4.feats4(q,v,e,ns),
 'f5': lambda q,v,e,ns,m: f5.feats5(q,v,e,ns,m),
}

def build(data,max_n,views,model):
 Xs={v:[] for v in views}; Y=[]
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   for name in views: Xs[name].append(VIEWS[name](q,v,e,ns,model))
   Y.append(1 if abs(v-g)<1e-6 else 0)
 return {k:np.array(v) for k,v in Xs.items()},np.array(Y)

def evaluate(models,data,max_n,views,model,mode='prob'):
 ok=0;n=0;orc=0
 for q,g in data:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  if not allv: continue
  n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  Ps=[]
  for name in views:
   F=np.array([VIEWS[name](q,v,e,ns,model) for v,e in cs])
   Ps.append(np.mean([c.predict_proba(F)[:,1] for c in models[name]],axis=0))
  if mode=='vote':
   # 各视图 top-3 投票
   votes=np.zeros(len(cs))
   for p in Ps:
    for idx in np.argsort(-p)[:3]: votes[idx]+=1
   pick=int(np.argmax(votes*1.0 + 1e-6*np.mean(Ps,axis=0)))
  else:
   pick=int(np.argmax(np.mean(Ps,axis=0)))
  v=cs[pick][0]; ok+=abs(v-g)<1e-6
 return n,ok,orc

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 ap.add_argument('--views',default='base,f2,f4,f5')
 ap.add_argument('--mode',default='prob')
 ap.add_argument('--iter',type=int,default=150)
 ap.add_argument('--lr',type=float,default=0.08)
 ap.add_argument('--depth',type=int,default=6)
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 views=a.views.split(',')
 model=f5.load_model()
 Xs,Y=build(load(a.train),a.max_n,views,model)
 print('rows',len(Y),'pos',Y.sum(),file=sys.stderr)
 models={}
 for name in views:
  models[name]=[]
  for s in seeds:
   c=HistGradientBoostingClassifier(max_iter=a.iter,learning_rate=a.lr,max_depth=a.depth,random_state=s)
   c.fit(Xs[name],Y); models[name].append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  n,ok,orc=evaluate(models,load(path),a.max_n,views,model,a.mode)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc,'views':views,'mode':a.mode}))
if __name__=='__main__': main()
