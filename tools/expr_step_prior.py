#!/usr/bin/env python3
"""v0.16a 步骤级算子先验（目标 B：从 19k worked traces 学 角色/上下文→算子）：
训练数据：trace 每一步的 (op, 参与的数字集合) 为正例；随机换算子/随机换数字为负例。
特征：算子 one-hot + 参与数字的局部上下文词袋（TF-IDF）+ 数值特征。
推理：对候选表达式的每个内部节点，用其叶子数字集合计算 P(step valid)，
整棵候选的分数 = 各节点 log P 之和（或均值）。与 feats2 概率融合（w 在 val 选）。
train 学，val 选 w，locked 只验收。"""
import argparse,ast,json,re,sys,collections,math,numpy as np
from scipy import sparse
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
OPLIST=['+','-','*','/']
STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def num_ctx(q):
 """value -> 局部上下文词串（首次出现）。"""
 out={}
 for m in re.finditer(r'\d[\d,]*(?:\.\d+)?',q):
  v=round(float(m.group(0).replace(',','')),6)
  a=max(0,m.start()-40); b=min(len(q),m.end()+40)
  words=[w for w in re.findall(r'[a-z]+',q[a:b].lower()) if w not in STOP]
  out.setdefault(v,' '.join(words))
 return out

def leaves_ctx(q,leaves,ctx):
 return ' '.join(ctx.get(round(v,6),'') for v in sorted(leaves))

def build_train(train='/mnt/models/v16a/train6000_clean.jsonl'):
 # qid -> question via steps_all; graph steps
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 qtext={v:k for k,v in qmap.items()}
 qset=set()
 for l in open(train):
  try: qset.add(json.loads(l)['question'])
  except: pass
 steps=collections.defaultdict(list)
 for l in open('/mnt/models/v19/gsm8k_train_graph.jsonl'):
  try: d=json.loads(l)
  except: continue
  if qmap.get(d['qid']) in qset: steps[d['qid']].append(d)
 rows=[]; rng=np.random.RandomState(0)
 for qid,ss in steps.items():
  q=qmap[qid]; ctx=num_ctx(q); qn=set(round(x,6) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q) for x in [float(x.replace(',',''))])
  # 计算每步叶子集合
  leaves_of={}; byres={}
  for d in sorted(ss,key=lambda x:x['step']):
   ls=set()
   for v,src in d['operands']:
    v=round(float(v),6)
    if src=='question':
     if v in qn: ls.add(v)
    elif src=='prev':
     ls|=leaves_of.get(v,set())
   leaves_of[round(float(d['result']),6)]=set(ls)
   byres[round(float(d['result']),6)]=ls
   if d['op'] not in OPLIST or not ls: continue
   pos=(d['op'],frozenset(ls))
   rows.append((pos,leaves_ctx(q,ls,ctx),qn,True))
   # 负例1：换算子
   for o in OPLIST:
    if o!=d['op']:
     rows.append(((o,frozenset(ls)),leaves_ctx(q,ls,ctx),qn,False))
   # 负例2：同算子换数字集合
   for _ in range(2):
    if len(qn)<=1: continue
    k=int(rng.randint(1,min(3,len(qn))))
    if len(qn)<=k: continue
    ls2=set(rng.choice(sorted(qn),size=k,replace=False).tolist())
    if frozenset(ls2)==frozenset(ls): continue
    rows.append(((d['op'],frozenset(ls2)),leaves_ctx(q,ls2,ctx),qn,False))
 print('step rows',len(rows),'pos',sum(1 for r in rows if r[3]),file=sys.stderr)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=3,max_features=20000)
 Xtxt=vec.fit_transform([r[1] for r in rows])
 def dense(r):
  (op,ls),txt,qn,lab=r
  vals=list(ls)
  return [float(op=='+'),float(op=='-'),float(op=='*'),float(op=='/'),
          float(len(vals)), float(len(vals)==len(qn)) if qn else 0.0,
          math.log1p(max(vals)) if vals else 0.0,
          math.log1p(sum(abs(x) for x in vals)) if vals else 0.0,
          float(all(x==int(x) for x in vals)) if vals else 0.0]
 X=sparse.hstack([Xtxt,sparse.csr_matrix(np.array([dense(r) for r in rows]))]).tocsr()
 y=np.array([1 if r[3] else 0 for r in rows])
 clf=LogisticRegression(max_iter=300,C=0.5,class_weight='balanced').fit(X,y)
 print('step prior trained',flush=True)
 return clf,vec

def cand_step_score(q,e,clf,vec):
 ctx=num_ctx(q)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return 0.0
 nodes=[]
 def rec(n):
  if isinstance(n,ast.Constant): return {round(float(n.value),6)}
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp):
   a=rec(n.left); b=rec(n.right)
   o=OPS.get(type(n.op),'?')
   ls=a|b
   nodes.append((o,frozenset(ls)))
   return ls
  return set()
 rec(t)
 if not nodes: return 0.0
 texts=[leaves_ctx(q,ls,ctx) for o,ls in nodes]
 Xt=vec.transform(texts)
 D=[]
 for (o,ls) in nodes:
  vals=list(ls)
  D.append([float(o=='+'),float(o=='-'),float(o=='*'),float(o=='/'),
            float(len(vals)), 0.0,
            math.log1p(max(vals)) if vals else 0.0,
            math.log1p(sum(abs(x) for x in vals)) if vals else 0.0,
            float(all(x==int(x) for x in vals)) if vals else 0.0])
 X=sparse.hstack([Xt,sparse.csr_matrix(np.array(D))]).tocsr()
 p=clf.predict_proba(X)[:,1]
 return float(np.sum(np.log(np.clip(p,1e-6,1))))

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--dump',default='_bench/artifacts/probs_clean')
 ap.add_argument('--val','--val_path',dest='val',default='/mnt/models/v16a/val1473.jsonl')
 a=ap.parse_args()
 clf,vec=build_train()
 val=json.load(open(a.dump+'/val.json')); lock=json.load(open(a.dump+'/locked.json'))
 def precompute(rows):
  out=[]
  for r in rows:
   q=r['q']; cs=r['cands']
   ss=[cand_step_score(q,c[2],clf,vec) for c in cs]
   out.append((r,ss))
  return out
 pv=precompute(val); print('val precomputed',flush=True)
 def ev(pre,w):
  ok=0
  for r,ss in pre:
   cs=r['cands']; g=r['gold']
   best=max(range(len(cs)),key=lambda i: math.log(max(cs[i][1],1e-9))+w*ss[i])
   ok+=abs(cs[best][0]-g)<1e-9
  return ok
 best=None
 for w in (0.0,0.02,0.05,0.1,0.2,0.3,0.5,0.8,1.0):
  ok=ev(pv,w); print('val w',w,ok,'/',len(val),flush=True)
  if best is None or ok>best[1]: best=(w,ok)
 w=best[0]
 pl=precompute(lock)
 print(json.dumps({'val_best_w':w,'val_best':best[1],'locked':ev(pl,w),'locked_base':ev(pl,0.0)}))
if __name__=='__main__': main()
