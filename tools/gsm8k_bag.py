#!/usr/bin/env python3
"""v0.20 候选池 + verifier：多候选简单程序，按题干约束选。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
import gsm8k_case_pos as cp
import gsm8k_rolematch as rm
import gsm8k_semantic as sem
import ilp_learner as ilp
_ILP=None
_RM=None
from gsm8k_verifier import score
def cands(q,rows,rules):
 global _RM
 if _RM is None: _RM=rm.load('/mnt/models/v19/procedure_train6k.jsonl')
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 d={'g':g.solve(q),'r':r.solve(q,rules),'c':c.solve(q,rows),'p':cp.solve(q,rows)}
 try: d['role']=rm.solve(q,_RM)
 except Exception: d['role']=None
 try: d['sem']=sem.solve(q,None)
 except Exception: d['sem']=None
 global _ILP
 try:
  if _ILP is None: _ILP=ilp.learn()
  # 用 ILP 规则按数字顺序执行一个候选
  import re
  ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  if len(ns)>=2:
   acc=ns[0]
   for i in range(1,len(ns)):
    pos=q.find(str(int(ns[i]))) if ns[i]==int(ns[i]) else q.find(str(ns[i]))
    ctx=q[:pos] if pos>0 else q
    o=ilp.choose(ctx,_ILP) or '+'
    acc={'+':acc+ns[i],'-':acc-ns[i],'*':acc*ns[i],'/':acc/ns[i] if ns[i] else 0}[o]
   d['ilp']=acc
  else: d['ilp']=None
 except Exception: d['ilp']=None
 if len(ns)>=2:
  d['sum']=sum(ns); d['sub']=ns[0]-sum(ns[1:]); d['prod']=ns[0]*ns[1]
  d['ratio']=ns[0]/ns[1] if ns[1] else None
  d['max']=max(ns); d['min']=min(ns); d['pair']=ns[0]+ns[1]; d['diff']=abs(ns[0]-ns[1])
 if len(ns)>=3:
  d['sp']=(ns[0]+ns[1])*ns[2]; d['mul']=ns[0]*(ns[1]+ns[2])
 return {k:v for k,v in d.items() if v is not None}
def pick(q,rows,rules):
 d=cands(q,rows,rules)
 k=max(d,key=lambda k:score(q,d[k]))
 return k,d[k]
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train); ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: _,v=pick(d['question'],rows,rules)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(a.test,ok,'/',n)
if __name__=='__main__': main()
