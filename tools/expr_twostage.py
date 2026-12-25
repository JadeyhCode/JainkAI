#!/usr/bin/env python3
"""v0.16a 两阶段 rerank：
阶段1 在 DP 候选上用 feats2 集成打分，取 top-K；
阶段2 对这 K 个候选做“一步常量扩展”（从 train traces 学到的常量表 × + - * /），
再用第二阶段分类器在扩展候选上重排。
训练：阶段1 用 train6000_clean；阶段2 用 val1473（阶段1 的样本外预测，避免泄漏）；
dev200 选 K/常量表大小，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_cue_feats as cf
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def trace_constants(path='/mnt/models/v19/gsm8k_train_graph.jsonl',topn=15):
 import collections
 c=collections.Counter()
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  q=qmap.get(d['qid'],'')
  qn=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  try: t=ast.parse(d['expr'],mode='eval').body
  except Exception: continue
  def lits(n):
   if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)): return [float(n.value)]
   if isinstance(n,ast.UnaryOp): return lits(n.operand)
   if isinstance(n,ast.BinOp): return lits(n.left)+lits(n.right)
   return []
  for x in lits(t):
   if not any(abs(x-y)<1e-9 for y in qn): c[round(x,6)]+=1
 return [float(k) for k,_ in c.most_common(topn)]

OPS=[('+',lambda a,b:a+b),('-',lambda a,b:a-b),('*',lambda a,b:a*b),('/',lambda a,b:a/b if b else None)]

def stage1_feats(q,v,e,ns):
 return f2.feats2(q,v,e,ns)

CUE_MODEL=None

def _cue_model():
 global CUE_MODEL
 if CUE_MODEL is None:
  try: CUE_MODEL=cf.load_model()
  except Exception: CUE_MODEL=False
 return CUE_MODEL or None

def stage2_feats(q,v,e,ns,base_p,const,op,orig_v):
 """第二阶段特征：扩展后的表达式特征 + stage1 概率 + 常量/算子与题干 cue 的匹配度。"""
 m=_cue_model()
 out=list(f2.feats2(q,v,e,ns))
 cs=cf.cue_set(q)
 if m and cs:
  cp=max(cf.prob(m.lit[c],round(const,6)) for c in cs) if const else 0.0
  op_prob=max(cf.prob(m.op[c],op) for c in cs) if op else 0.0
 else:
  cp=0.0; op_prob=0.0
 out += [base_p, const, np.log1p(abs(const)) if const else 0.0,
         1.0 if op=='+' else 0.0, 1.0 if op=='-' else 0.0,
         1.0 if op=='*' else 0.0, 1.0 if op=='/' else 0.0,
         cp, op_prob, float(bool(cs) and cp>0.3), float(bool(cs) and op_prob>0.5),
         float(any(abs(const-x)<1e-9 for x in ns)) if const else 0.0,
         orig_v, float(op=='orig')]
 return out

def build_stage1(train):
 X=[];Y=[]
 for q,g in load(train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(stage1_feats(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def topk(clfs,q,ns,K):
 allv=dp.enum(ns,4)
 cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
 if not cs: return []
 F=np.array([stage1_feats(q,v,e,ns) for v,e in cs])
 p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
 order=np.argsort(-p)[:K]
 return [(cs[i][0],cs[i][1],float(p[i])) for i in order]

def stage2_rows(rows,clfs,consts,K):
 X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q)
  for v,e,p1 in topk(clfs,q,ns,K):
   # 原候选本身
   X.append(stage2_feats(q,v,e,ns,p1,0.0,'orig',v)); Y.append(1 if abs(v-g)<1e-6 else 0)
   for c in consts:
    for op,fn in OPS:
     nv=fn(v,c)
     if nv is None or abs(nv)>1e9: continue
     ne=f'({e} {op} {c})'
     X.append(stage2_feats(q,nv,ne,ns,p1,c,op,v)); Y.append(1 if abs(nv-g)<1e-6 else 0)
 return np.array(X),np.array(Y)

def eval_stage2(clf2,clfs,rows,consts,K):
 ok=0;n=0;orc1=0;orc2=0
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  n+=1
  orc1+=any(abs(v-g)<1e-6 for v in allv)
  top=topk(clfs,q,ns,K)
  cands=[]
  for v,e,p1 in top:
   cands.append((v,e,p1,0.0,'orig',v))
   for c in consts:
    for op,fn in OPS:
     nv=fn(v,c)
     if nv is None or abs(nv)>1e9: continue
     cands.append((nv,f'({e} {op} {c})',p1,c,op,v))
  if any(abs(c[0]-g)<1e-6 for c in cands): orc2+=1
  F=np.array([stage2_feats(q,v,e,ns,p1,c,op,ov) for v,e,p1,c,op,ov in cands])
  p=clf2.predict_proba(F)[:,1]
  v=cands[int(np.argmax(p))][0]
  ok+=abs(v-g)<1e-6
 return n,ok,orc1,orc2

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--stage2',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--dev',default='tests/data/gsm8k_dev200.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--K',type=int,default=8)
 ap.add_argument('--consts',type=int,default=12)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 consts=trace_constants(topn=a.consts)
 print('consts',consts,file=sys.stderr)
 X,Y=build_stage1(a.train)
 print('stage1 rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 X2,Y2=stage2_rows(load(a.stage2),clfs,consts,a.K)
 print('stage2 rows',len(X2),'pos',Y2.sum(),file=sys.stderr)
 clf2=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=6,random_state=1)
 clf2.fit(X2,Y2)
 for name,path in [('dev',a.dev),('test',a.test)]:
  n,ok,orc1,orc2=eval_stage2(clf2,clfs,load(path),consts,a.K)
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle_dp':orc1,'oracle_stage2':orc2,'K':a.K,'consts':a.consts}))
if __name__=='__main__': main()
