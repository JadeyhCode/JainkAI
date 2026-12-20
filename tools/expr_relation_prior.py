#!/usr/bin/env python3
"""v0.16a 关系短语先验（目标 B 关系执行的最简版本）：
从 train 的 worked trace 学 “题干关系短语 → 步骤算子” 的共现统计
（"times as many"→*，"more than"→+，"left/remain"→-，"in total/together"→+，"each/per"→*，"half/third"→/ 等），
对候选表达式：统计其叶子上下文窗口内关系短语与节点算子的匹配数/冲突数，
作为 rerank 特征（权重 w 在 val 选）。纯符号计数，train 学。"""
import argparse,ast,json,re,sys,collections,math,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
OPLIST=['+','-','*','/']
PHRASES=[
 ('times as many','*'),('twice as many','*'),('half as many','/'),('more than','+'),
 ('less than','-'),('fewer than','-'),('left','-'),('remain','-'),('in total','+'),
 ('together','+'),('altogether','+'),('each','*'),('per','*'),('half','/'),('twice','*'),
 ('double','*'),('dozen','*'),('total','+'),('gave','-'),('spent','-'),('ate','-'),
 ('sold','-'),('bought','+'),('added','+'),('split','/'),('divide','/'),('share','/'),
]

def phrase_ops(q):
 q=q.lower(); found=[]
 for p,o in PHRASES:
  if p in q: found.append((p,o))
 return found

def node_context(q,leaf_vals):
 ql=q.lower()
 for p,o in PHRASES:
  if p in ql:
   # 短语出现位置附近是否有该叶子的数字文本
   pass
 return None

def cand_feats(q,e,found):
 """候选树每个内部节点的算子与题干关系短语是否一致：
  - 一致：节点算子出现在 found 的算子集合
  - 不一致：found 有该算子但候选没用 / 候选用了但 found 没有
"""
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*8
 ops=[]
 def rec(n):
  if isinstance(n,ast.BinOp):
   ops.append(OPS.get(type(n.op),'?')); rec(n.left); rec(n.right)
  elif isinstance(n,ast.UnaryOp): rec(n.operand)
 rec(t)
 fops=set(o for _,o in found)
 used=set(ops)
 hit=len(used&fops); miss=len(fops-used); extra=len(used-fops)
 return [float(hit),float(miss),float(extra),float(len(ops)),
         float(hit)/max(1,len(fops)), float(len(found)), float('*' in used and 'times as many' in q.lower()),
         float('-' in used and ('left' in q.lower() or 'remain' in q.lower()))]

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
 # 先验：从 train gold 终式学 短语→算子 的支持率（输出统计）
 cnt=collections.Counter(); tot=collections.Counter()
 for q,g in load(a.train):
  found=phrase_ops(q)
  if not found: continue
  allv=dp.enum(dp.numbers(q),4)
  golds=[e for v,e in allv.items() if abs(v-g)<1e-6]
  if not golds: continue
  try: t=ast.parse(golds[0],mode='eval').body
  except Exception: continue
  ops=set()
  def rec(n):
   if isinstance(n,ast.BinOp): ops.add(OPS.get(type(n.op),'?')); rec(n.left); rec(n.right)
   elif isinstance(n,ast.UnaryOp): rec(n.operand)
  rec(t)
  for p,o in found:
   tot[p]+=1; cnt[p]+= (o in ops)
 print('phrase->op support',{p:round(cnt[p]/max(1,tot[p]),2) for p,_ in PHRASES if tot[p]},file=sys.stderr)
 # 特征化 rerank
 def fv(q,v,e,ns):
  return f2.feats2(q,v,e,ns)+cand_feats(q,e,phrase_ops(q))
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),file=sys.stderr)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([fv(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
