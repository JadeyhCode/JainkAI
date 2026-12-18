#!/usr/bin/env python3
import json,re,sys,time
sys.path.insert(0,'tools')
from link_batch import batch_parse, clauses
def run(path):
 rows=[json.loads(l) for l in open(path) if l.strip()]
 sents=[]; owner=[]
 for i,d in enumerate(rows):
  for cl in clauses(d['question']):
   sents.append(cl); owner.append(i)
 t=time.time(); res=batch_parse(sents,timeout=300)
 ok=sum(1 for x in res if x); qok=len({owner[i] for i,x in enumerate(res) if x})
 print(path,'clauses',len(sents),'ok',ok,'questions_any',qok,'/',len(rows),'sec',round(time.time()-t,1))
if __name__=='__main__':
 for p in sys.argv[1:]: run(p)
