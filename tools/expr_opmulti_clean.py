#!/usr/bin/env python3
"""v0.16a op-multiset 融合的干净协议复核：
op-multiset 分类器（train6000 训练）+ probs_clean 概率 dump（train6000 单种子模型），
val 选 w，locked 只验收。修复上一轮 val 用 train+dev 模型导致的选择污染。"""
import argparse,ast,json,re,sys,collections,math
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}

def opmulti(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return ()
 c=collections.Counter()
 def rec(n):
  if isinstance(n,ast.BinOp):
   c[OPS.get(type(n.op),'?')]+=1; rec(n.left); rec(n.right)
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
 rec(t)
 return tuple(sorted(c.items()))

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--dump',default='_bench/artifacts/probs_clean')
 a=ap.parse_args()
 tr=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  m=opmulti(e)
  if m: tr.append((d['question'],m))
 cnt=collections.Counter(m for _,m in tr)
 keep={m for m,n in cnt.items() if n>=5}
 tr=[(q,m) for q,m in tr if m in keep]
 classes=sorted(keep); cidx={m:i for i,m in enumerate(classes)}
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 X=vec.fit_transform([q for q,_ in tr])
 clf=LogisticRegression(max_iter=300,class_weight='balanced').fit(X,[cidx[m] for _,m in tr])
 print('classes',len(classes),'rows',len(tr),file=sys.stderr)
 def mprobs(q):
  p=clf.predict_proba(vec.transform([q]))[0]
  return {classes[i]:float(p[i]) for i in range(len(classes))}
 def ev(rows,w):
  ok=0;n=0
  for r in rows:
   q=r['q']; cs=r['cands']; g=r['gold']
   mp=mprobs(q)
   def sc(c):
    e=c[2]; mm=opmulti(e)
    return math.log(max(c[1],1e-9))+w*math.log(max(mp.get(mm,1e-9),1e-9))
   best=max(cs,key=sc)
   ok+=abs(best[0]-g)<1e-9; n+=1
  return ok,n
 val=json.load(open(a.dump+'/val.json')); lock=json.load(open(a.dump+'/locked.json'))
 best=None
 for w in (0.0,0.1,0.2,0.3,0.5,0.8,1.0,1.5,2.0):
  ok,n=ev(val,w)
  print('val w',w,ok,'/',n,flush=True)
  if best is None or ok>best[1]: best=(w,ok)
 w=best[0]
 ok,n=ev(lock,w); okb,_=ev(lock,0.0)
 print(json.dumps({'val_best_w':w,'val_best':best[1],'locked':ok,'locked_base':okb,'n':n}))
if __name__=='__main__': main()
