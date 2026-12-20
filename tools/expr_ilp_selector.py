#!/usr/bin/env python3
"""v0.16b P2：ILP 左折叠 + DP rerank 的选择器（干净协议）：
- train6000 按题 80/20 切 A/B；
- A 上训练 feats2 rerank 模型 + 学 ILP 规则（只用 A 的 trace steps）；
- B 上生成选择器训练样本（ILP 值是否正确 / DP top1 是否正确）；
- 选择器特征：verifier 分差、ILP 值是否在 DP top25、ILP 步数、DP 概率、关键词；
- val1473 选阈值，locked200 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, gsm8k_verifier as ver
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
KEYS=['total','altogether','together','left','remain','each','per','more than','times','half',
 'twice','percent','how much','how many','in all','every','average','difference','sum','sold',
 'gave','spent','bought','share','discount','cost','price']

def qid_map():
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 return {v:k for k,v in qmap.items()}

def learn_rules_from(qids,path='/mnt/models/v19/gsm8k_train_steps.jsonl',min_support=3,min_conf=0.55):
 cnt=collections.defaultdict(collections.Counter)
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  if d.get('qid') not in qids: continue
  try: t=ast.parse(d['expr'],mode='eval').body
  except Exception: continue
  if not isinstance(t,ast.BinOp): continue
  o=OPS.get(type(t.op))
  if not o: continue
  ctx=d.get('ctx','')
  for w in set(re.findall(r'[a-z]+',ctx.lower())): cnt[w][o]+=1
 rules={}
 for w,c in cnt.items():
  tot=sum(c.values()); o,n=c.most_common(1)[0]
  if n>=min_support and n/tot>=min_conf: rules[w]=(o,n/tot)
 return rules

def ilp_predict(q,rules):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 if len(ns)<2: return None,0
 acc=ns[0]; nops=0
 for i in range(1,len(ns)):
  pos=q.find(str(int(ns[i])) if ns[i]==int(ns[i]) else str(ns[i]))
  ctx=q[:pos] if pos>0 else q
  score=collections.Counter()
  for w in re.findall(r'[a-z]+',ctx.lower()):
   if w in rules: o,conf=rules[w]; score[o]+=conf
  o=score.most_common(1)[0][0] if score else '+'
  acc={'+':acc+ns[i],'-':acc-ns[i],'*':acc*ns[i],'/':acc/ns[i] if ns[i] else 0}[o]
  nops+=1
 return acc,nops

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def sel_feats(q,ilp_v,ilp_ops,dp_v,dp_prob,dp_pool):
 ql=q.lower()
 dscore=ver.score(q,ilp_v)-ver.score(q,dp_v) if ilp_v is not None else 0.0
 return [dscore, float(ilp_v is not None and abs(ilp_v-dp_v)<1e-9),
         float(ilp_v is not None and any(abs(ilp_v-x)<1e-9 for x in dp_pool)),
         float(ilp_ops), float(dp_prob), ilp_v or 0.0, dp_v,
         float(ilp_v is not None and ilp_v>=0), float(ilp_v is not None and abs(ilp_v-round(ilp_v))<1e-9),
         float(ilp_v is not None and ilp_v==0), float(ilp_v is not None and abs(ilp_v)>1e6),
         float(dp_v>max([float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)] or [0])),
         ]+[1.0 if k in ql else 0.0 for k in KEYS]

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seed',type=int,default=1)
 a=ap.parse_args()
 rows=load(a.train); qtext=qid_map()
 rng=np.random.RandomState(0); perm=rng.permutation(len(rows))
 nA=int(len(rows)*0.8)
 A=[rows[i] for i in perm[:nA]]; B=[rows[i] for i in perm[nA:]]
 qidsA=set(qtext[q] for q,_ in A if q in qtext)
 print('split',len(A),len(B),'qidsA',len(qidsA),flush=True)
 # rerank 模型（A）
 X=[];Y=[]
 for q,g in A:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y)
 base=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=a.seed).fit(X,Y)
 print('base trained',len(X),flush=True)
 rules=learn_rules_from(qidsA)
 print('rules',len(rules),flush=True)
 def predict(q):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: return None,None,None,[]
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
  p=base.predict_proba(F)[:,1]
  i=int(np.argmax(p))
  return cs[i][0], float(p[i]), [c[0] for c in cs], (ns,cs,F,p)
 # 选择器训练数据（B）
 M=[];MY=[]
 for q,g in B:
  dv,dprob,pool,rest=predict(q)
  if dv is None: continue
  iv,iops=ilp_predict(q,rules)
  M.append(sel_feats(q,iv,iops,dv,dprob,pool))
  MY.append(1 if iv is not None and abs(iv-g)<1e-6 else 0)
 M=np.array(M);MY=np.array(MY)
 print('selector rows',len(M),'pos',int(MY.sum()),flush=True)
 sel=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=4,random_state=1).fit(M,MY)
 def ev(rows,thr):
  ok=0;okbase=0;n=0;used=0
  for q,g in rows:
   dv,dprob,pool,rest=predict(q)
   if dv is None: continue
   iv,iops=ilp_predict(q,rules)
   n+=1; okbase+=abs(dv-g)<1e-9
   pick=dv
   if iv is not None:
    pr=float(sel.predict_proba(np.array([sel_feats(q,iv,iops,dv,dprob,pool)]))[0,1])
    if pr>=thr: pick=iv; used+=1
   ok+=abs(pick-g)<1e-9
  return ok,okbase,n,used
 best=None
 for thr in (0.3,0.5,0.6,0.7,0.8,0.9,0.95):
  o,b,n,u=ev(load(a.val),thr)
  print('val thr',thr,'sel',o,'base',b,'used',u,flush=True)
  if best is None or o>best[1]: best=(thr,o,b)
 thr=best[0]
 o,b,n,u=ev(load(a.test),thr)
 print(json.dumps({'val_best_thr':thr,'val':best[1],'val_base':best[2],'locked':o,'locked_base':b,'n':n,'used':u}))
if __name__=='__main__': main()
