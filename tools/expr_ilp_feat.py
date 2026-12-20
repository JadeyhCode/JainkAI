#!/usr/bin/env python3
"""v0.16b P2：ILP 左折叠预测值作为 rerank 特征（干净协议）。
ILP 规则从 train6000 对应的 trace steps 学习（不碰 val/locked）。
候选特征：是否等于 ILP 预测值、差值、是否在池中等。
train6000 训练 3 种子 HistGB，val 只验收（不选），locked 只验收。"""
import argparse,ast,json,re,sys,collections,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}

def qid_map():
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 return {v:k for k,v in qmap.items()}

def learn_rules(qids,min_support=3,min_conf=0.55):
 cnt=collections.defaultdict(collections.Counter)
 for l in open('/mnt/models/v19/gsm8k_train_steps.jsonl'):
  try: d=json.loads(l)
  except: continue
  if d.get('qid') not in qids: continue
  try: t=ast.parse(d['expr'],mode='eval').body
  except Exception: continue
  if not isinstance(t,ast.BinOp): continue
  o=OPS.get(type(t.op))
  if not o: continue
  for w in set(re.findall(r'[a-z]+',d.get('ctx','').lower())): cnt[w][o]+=1
 rules={}
 for w,c in cnt.items():
  tot=sum(c.values()); o,n=c.most_common(1)[0]
  if n>=min_support and n/tot>=min_conf: rules[w]=(o,n/tot)
 return rules

def ilp_predict(q,rules):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 if len(ns)<2: return None
 acc=ns[0]
 for i in range(1,len(ns)):
  pos=q.find(str(int(ns[i])) if ns[i]==int(ns[i]) else str(ns[i]))
  ctx=q[:pos] if pos>0 else q
  score=collections.Counter()
  for w in re.findall(r'[a-z]+',ctx.lower()):
   if w in rules: o,conf=rules[w]; score[o]+=conf
  o=score.most_common(1)[0][0] if score else '+'
  acc={'+':acc+ns[i],'-':acc-ns[i],'*':acc*ns[i],'/':acc/ns[i] if ns[i] else 0}[o]
 return acc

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
 rows=load(a.train); qtext=qid_map()
 qids=set(qtext[q] for q,_ in rows if q in qtext)
 rules=learn_rules(qids)
 print('rules',len(rules),'train qids',len(qids),flush=True)
 def feat(q,v,e,ns,iv):
  if iv is None:
   return f2.feats2(q,v,e,ns)+[0.0,0.0,0.0,0.0]
  return f2.feats2(q,v,e,ns)+[float(abs(v-iv)<1e-9), float(abs(v-iv)), float(v==iv), float(iv>=0)]
 X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  iv=ilp_predict(q,rules)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(feat(q,v,e,ns,iv)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   iv=ilp_predict(q,rules)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([feat(q,v,e,ns,iv) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
