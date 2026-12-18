#!/usr/bin/env python3
"""v0.16a 按句 links 缓存并合并：每句独立解析，句子成功率更高。"""
import json,multiprocessing as mp,re,sys,time
sys.path.insert(0,'tools')
from link_dep import parse_links
def clauses(q):
 parts=[x.strip() for x in re.split(r'(?<=[.?!])\s+',q) if x.strip()]
 return parts if parts else [q]
def one(d):
 all_links=[]
 for cl in clauses(d['question']):
  try: ls=parse_links(cl,timeout=20)
  except Exception: ls=None
  if ls: all_links.append(ls)
 return {'question':d['question'],'answer':d.get('answer',''),'clause_links':all_links}
def run(path,out,jobs=16):
 rows=[json.loads(l) for l in open(path) if l.strip()]
 t=time.time()
 with mp.Pool(jobs) as pool:
  res=pool.map(one,rows,chunksize=4)
 with open(out,'w') as f:
  for r in res: f.write(json.dumps(r,ensure_ascii=False)+'\n')
 print(path,'->',out,'questions',len(rows),'with_links',sum(1 for r in res if r['clause_links']),'sec',round(time.time()-t,1))
if __name__=='__main__':
 run(sys.argv[1],sys.argv[2])
