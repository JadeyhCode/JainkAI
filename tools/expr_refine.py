#!/usr/bin/env python3
"""v0.16a 两步精化：先取 top1 值 v1，再对未使用题干数字做一步运算 (v1 op x)，
训练精化分类器决定是否接受（替代/补充候选重排）。
训练：train6000 对半切分，A 训练基模型→B 上取 top1 生成精化候选（B 训练精化器），
B 训练基模型→A 同理；两半合并训练精化器。测试：用全 train6000 基模型（probs_clean dump top1）。
val 选阈值，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def used_of(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return set()
 s=set()
 def rec(n):
  if isinstance(n,ast.Constant): s.add(round(float(n.value),6))
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
  elif isinstance(n,ast.BinOp): rec(n.left); rec(n.right)
 rec(t); return s

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def refine_feats(q,v1,e1,op,x,v,prob1):
 ns=dp.numbers(q)
 try: t=ast.parse(e1,mode='eval').body
 except Exception: t=None
 nops1=sum(e1.count(o) for o in '+-*/')
 lv1=len(used_of(e1))
 return [float(op=='+'),float(op=='-'),float(op=='*'),float(op=='/'),
         float(prob1), v1, x, v, abs(v-v1), float(x==max(ns)) if ns else 0.0,
         float(x==min(ns)) if ns else 0.0, float(v==int(v)), float(v>=0),
         float(len(ns)), float(nops1), float(lv1),
         float(abs(v1-round(v1))<1e-9), float(x==int(x)),
         float('times' in q.lower()), float('half' in q.lower()),
         float('total' in q.lower() or 'altogether' in q.lower() or 'together' in q.lower()),
         float('left' in q.lower() or 'remain' in q.lower()),
         float('each' in q.lower() or 'per' in q.lower()),
         float('more' in q.lower()), float('less' in q.lower() or 'fewer' in q.lower())]

def build_pool(rows):
 data=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  data.append((q,g,ns,cs,F))
 return data

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--dump',default='_bench/artifacts/probs_clean')
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 rows=load(a.train)
 half=len(rows)//2
 rng=np.random.RandomState(0); idx=rng.permutation(len(rows))
 A=[rows[i] for i in idx[:half]]; B=[rows[i] for i in idx[half:]]
 print('split',len(A),len(B),flush=True)
 R=[];RY=[]
 for tr,te in [(A,B),(B,A)]:
  data_tr=build_pool(tr); data_te=build_pool(te)
  Xtr=[];Ytr=[]
  for q,g,ns,cs,F in data_tr:
   for (v,e),lab in zip(cs,[1 if abs(v-g)<1e-6 else 0 for v,e in cs]):
    Xtr.append(f2.feats2(q,v,e,ns)); Ytr.append(lab)
  base=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed).fit(np.array(Xtr),np.array(Ytr))
  print('base trained',len(Xtr),flush=True)
  for q,g,ns,cs,F in data_te:
   p=base.predict_proba(F)[:,1]
   i=int(np.argmax(p)); v1,e1=cs[i]; prob1=float(p[i])
   used=used_of(e1); unused=[x for x in ns if round(x,6) not in used]
   for x in unused:
    for op in ('+','-','*','/'):
     try:
      v=v1+x if op=='+' else v1-x if op=='-' else v1*x if op=='*' else (v1/x if x else None)
     except Exception: v=None
     if v is None or abs(v)>1e9: continue
     R.append(refine_feats(q,v1,e1,op,x,v,prob1)); RY.append(1 if abs(v-g)<1e-9 else 0)
  print('refine rows so far',len(R),flush=True)
 R=np.array(R);RY=np.array(RY)
 print('refine rows',len(R),'pos',RY.sum(),flush=True)
 rclf=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=5,random_state=1).fit(R,RY)
 # 测试：用 probs_clean dump top1
 for name,path in [('val',a.val),('test',a.test)]:
  recs=json.load(open(a.dump+'/%s.json'%('val' if name=='val' else 'locked')))
  ok=0;okbase=0;n=0
  for r in recs:
   q=r['q']; g=r['gold']; cs=r['cands']; v1,prob1,e1=cs[0][0],cs[0][1],cs[0][2]
   ns=dp.numbers(q); used=used_of(e1); unused=[x for x in ns if round(x,6) not in used]
   best=None
   for x in unused:
    for op in ('+','-','*','/'):
     try: v=v1+x if op=='+' else v1-x if op=='-' else v1*x if op=='*' else (v1/x if x else None)
     except Exception: v=None
     if v is None or abs(v)>1e9: continue
     f=refine_feats(q,v1,e1,op,x,v,prob1)
     pr=float(rclf.predict_proba(np.array([f]))[0,1])
     if best is None or pr>best[0]: best=(pr,v,op,x)
   n+=1
   okbase+=abs(v1-g)<1e-9
   pick=v1
   if best is not None and best[0]>=0.5: pick=best[1]
   ok+=abs(pick-g)<1e-9
  print(name,'base',okbase,'with refine(0.5)',ok,'n',n,flush=True)
  # 阈值扫描：保存每题精化候选分数
  sweep=json.dumps({'base':okbase,'n':n})
  # 重新计算每题最佳精化分数用于扫描
  scores=[]
  for r in recs:
   q=r['q']; g=r['gold']; cs=r['cands']; v1,prob1,e1=cs[0][0],cs[0][1],cs[0][2]
   ns=dp.numbers(q); used=used_of(e1); unused=[x for x in ns if round(x,6) not in used]
   best=None
   for x in unused:
    for op in ('+','-','*','/'):
     try: v=v1+x if op=='+' else v1-x if op=='-' else v1*x if op=='*' else (v1/x if x else None)
     except Exception: v=None
     if v is None or abs(v)>1e9: continue
     f=refine_feats(q,v1,e1,op,x,v,prob1)
     pr=float(rclf.predict_proba(np.array([f]))[0,1])
     if best is None or pr>best[0]: best=(pr,v)
   scores.append((best[0] if best else 0.0,best[1] if best else v1,v1,g))
  import numpy as np2
  arr=np2.array([s[0] for s in scores])
  for thr in (0.01,0.02,0.03,0.05,0.08,0.1,0.15,0.2,0.3):
   o=sum(1 for s in scores if (s[1] if s[0]>=thr else s[2])==s[3] or abs((s[1] if s[0]>=thr else s[2])-s[3])<1e-9)
   print(name,'thr',thr,'acc',o,'maxprob',round(float(arr.max()),3),flush=True)
if __name__=='__main__': main()
