#!/usr/bin/env python3
"""v0.16a links 角色特征 rerank。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er, dep_roles4 as d4
from sklearn.ensemble import HistGradientBoostingClassifier
def load_links(p):
 out={}
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  out[d['question']]=d.get('clause_links',[])
 return out
def lfeats(cl,e,ns):
 rs=d4.roles_from_clause_links(cl)
 cnt={'price':0,'rate':0,'quantity':0,'remain':0,'whole':0,'part':0}
 for x in rs: cnt[x['role']]=cnt.get(x['role'],0)+1
 ops=e.count('+'),e.count('-'),e.count('*'),e.count('/')
 return [cnt['price'],cnt['rate'],cnt['quantity'],cnt['remain'],cnt['whole'],cnt['part'],len(rs),*ops,len(ns)]
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/mnt/models/v19/train_full.jsonl'); ap.add_argument('--links-train',default='/mnt/models/v16a/train_links.jsonl'); ap.add_argument('--links-test',default='/mnt/models/v16a/dev_links.jsonl'); ap.add_argument('--max-n',type=int,default=4); a=ap.parse_args()
 tr=load_links(a.links_train); te=load_links(a.links_test)
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n); cl=tr.get(q,[])
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(er.feats(q,v,e,ns)+lfeats(cl,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),'pos',Y.sum(),'links_cov',sum(1 for q,_ in load(a.train) if tr.get(q)),file=sys.stderr)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1); clf.fit(X,Y)
 ok=0;n=0;oracle=0
 for q,g in load(a.test):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n); cl=te.get(q,[])
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([er.feats(q,v,e,ns)+lfeats(cl,e,ns) for v,e in cands]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
