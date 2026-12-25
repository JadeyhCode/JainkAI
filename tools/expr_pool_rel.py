#!/usr/bin/env python3
"""v0.16b 池内相对特征 + 中间量中心性：
- 相对特征：候选值在本题候选池中的 z-score、秩、是否最大/最小、对数相对均值；
- 中心性：候选值作为其他候选表达式内部节点（中间量）出现的次数。
train6000 训练 3 种子 feats2 HistGB，val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def inter_vals(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 out=[]
 def rec(n):
  if isinstance(n,ast.BinOp):
   a=rec(n.left); b=rec(n.right)
   if a is None or b is None: return None
   if isinstance(n.op,ast.Add): v=a+b
   elif isinstance(n.op,ast.Sub): v=a-b
   elif isinstance(n.op,ast.Mult): v=a*b
   elif isinstance(n.op,ast.Div):
    if not b: return None
    v=a/b
   else: return None
   out.append(round(v,6)); return v
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.Constant): return float(n.value)
  return None
 rec(t); return out

def pool_feats(q,allv):
 vals=[v for v in allv if abs(v)<1e9]
 a=np.array(vals)
 mu=float(a.mean()); sd=float(a.std())+1e-9
 lv=np.log1p(np.abs(a)); lmu=float(lv.mean()); lsd=float(lv.std())+1e-9
 order=np.argsort(np.argsort(a))
 mx=float(a.max()); mn=float(a.min())
 # 中心性：值作为其他候选内部节点的次数
 cnt={}
 for v,e in allv.items():
  if abs(v)>1e9: continue
  for x in inter_vals(e):
   cnt[x]=cnt.get(x,0)+1
 out={}
 for i,v in enumerate(vals):
  out[round(v,6)]=[float((v-mu)/sd), float((np.log1p(abs(v))-lmu)/lsd),
                   float(order[i])/max(1,len(vals)), float(v==mx), float(v==mn),
                   float(cnt.get(round(v,6),0)), float(cnt.get(round(v,6),0))/max(1,len(vals))]
 return out

def pf_of(pf,v):
 return pf.get(round(v,6),[0.0]*7)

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
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  pf=pool_feats(q,allv)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)+pf_of(pf,v)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   pf=pool_feats(q,allv)
   F=np.array([f2.feats2(q,v,e,ns)+pf_of(pf,v) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
