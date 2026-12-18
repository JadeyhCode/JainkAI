#!/usr/bin/env python3
"""v0.16a DP 表达式 rerank：train gold 标正确表达式；非神经树/线性模型。"""
import json,re,sys,numpy as np,os
sys.path.insert(0,'tools')
import expr_dp as dp
from sklearn.ensemble import HistGradientBoostingClassifier
KEYS=['total','altogether','together','left','remain','each','per','more than','times','half','twice','percent','discount','cost','price','sold','gave','spent','bought','share']
def feats(q,v,e,n):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 ops=e.count('+'),e.count('-'),e.count('*'),e.count('/')
 return [1.0, v, abs(v), v/max(1,max(ns)) if ns else 0, len(e), len(ns), *ops,
         *[1.0 if k in q.lower() else 0.0 for k in KEYS],
         int(abs(v-round(v))<1e-9), int(v>=0), int(any(abs(v-x)<1e-9 for x in ns)),
         int('/' in e), int('*' in e), int('-' in e), len(ns)]
def rows(q,gold,max_n=4):
 ns=dp.numbers(q); allv=dp.enum(ns,max_n)
 if not allv: return [],[]
 X=[];Y=[]
 for v,e in allv.items():
  if abs(v)>1e9: continue
  X.append(feats(q,v,e,ns)); Y.append(1 if abs(v-gold)<1e-6 else 0)
 return X,Y
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def main():
 ap=__import__('argparse').ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v19/train_full.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--save-model',default=''); a=ap.parse_args()
 X=[];Y=[]; t=load(a.train)
 for q,g in t:
  x,y=rows(q,g,a.max_n); X+=x; Y+=y
 X=np.array(X);Y=np.array(Y); print('train rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=int(__import__('os').environ.get('ITER','150')),learning_rate=float(__import__('os').environ.get('LR','0.08')),max_depth=int(__import__('os').environ.get('DEPTH','6')),random_state=1); clf.fit(X,Y)
 if a.save_model:
  import pickle; pickle.dump(clf,open(a.save_model,'wb'))
 ok=0;n=0;oracle=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([feats(q,v,e,ns) for v,e in cands]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]
  ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}),file=sys.stderr)
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
