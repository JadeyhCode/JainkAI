#!/usr/bin/env python3
"""v0.16a val 特征对比：base / +relative / +rule / +operand。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_rerank as er
from sklearn.ensemble import HistGradientBoostingClassifier
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def rule_feats(q,e,ns):
 # 简单规则特征：是否用全数字、是否含除法/乘法、结果整数
 return [len(e), e.count('+'), e.count('-'), e.count('*'), e.count('/'),
         int(abs(round(float(eval_expr(e) or 0))-float(eval_expr(e) or 0))<1e-9) if False else 0,
         len(ns)]
def eval_expr(e):
 try: return float(eval(e))
 except Exception: return None
def rel_feats(vals):
 arr=np.array([float(v) for v,_ in vals]); mean=arr.mean(); std=arr.std()+1e-9; mx=np.abs(arr).max()+1e-9; mn=arr.min(); mxv=arr.max()
 order=np.argsort(np.argsort(arr))
 return [[float(v)/mx,(float(v)-mean)/std,order[i]/max(1,len(arr)-1),float(v)/max(1e-9,abs(mn)) if mn else 0.0,int(order[i]==len(arr)-1),len(arr)] for i,(v,e) in enumerate(vals)]
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--train',default='/mnt/models/v16a/train6000.jsonl'); ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl'); ap.add_argument('--max-n',type=int,default=4); ap.add_argument('--mode',default='base'); a=ap.parse_args()
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cands: continue
  R=rel_feats(cands) if a.mode=='rel' else None
  for i,(v,e) in enumerate(cands):
   X.append(er.feats(q,v,e,ns)+(R[i] if R else [])+(rule_feats(q,e,ns) if a.mode=='rule' else [])); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y)
 clf=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=1).fit(X,Y)
 ok=0;n=0;oracle=0
 for q,g in load(a.val):
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  if not allv: continue
  n+=1; oracle+=any(abs(v-g)<1e-6 for v in allv)
  cands=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cands: continue
  R=rel_feats(cands) if a.mode=='rel' else None
  F=np.array([er.feats(q,v,e,ns)+(R[i] if R else [])+(rule_feats(q,e,ns) if a.mode=='rule' else []) for i,(v,e) in enumerate(cands)]); p=clf.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
 print(json.dumps({'mode':a.mode,'n':n,'single':ok,'oracle':oracle}))
if __name__=='__main__': main()
