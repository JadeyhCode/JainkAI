#!/usr/bin/env python3
"""v0.16a 预解析缓存：question -> 子句树列表（JSON）。"""
import json,re,sys,time
sys.path.insert(0,'tools')
from link_batch import batch_parse, clauses
def run(path,out):
 rows=[json.loads(l) for l in open(path) if l.strip()]
 sents=[]; owner=[]
 for i,d in enumerate(rows):
  for cl in clauses(d['question']):
   sents.append(cl); owner.append(i)
 t=time.time(); res=batch_parse(sents,timeout=900)
 trees=[[] for _ in rows]
 for i,x in enumerate(res):
  if x: trees[owner[i]].append(x)
 with open(out,'w') as f:
  for d,ts in zip(rows,trees):
   f.write(json.dumps({'question':d['question'],'answer':d['answer'],'trees':ts},ensure_ascii=False)+'\n')
 print(path,'->',out,'questions',len(rows),'parsed',sum(1 for t in trees if t),'sec',round(time.time()-t,1))
if __name__=='__main__':
 run(sys.argv[1],sys.argv[2])
