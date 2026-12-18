#!/usr/bin/env python3
"""v0.16a 并行子句解析缓存：每子句一个 link-parser 进程，避免批处理错位。"""
import json,multiprocessing as mp,re,subprocess,sys,time
def parse_clause(text):
 text=text.replace('\n',' ').replace('!','.').replace(';','.').strip()
 if not text: return None
 try:
  p=subprocess.run(['link-parser','-graphics=0','-constituents=1','-limit=1'],input=text+'\n',capture_output=True,text=True,timeout=15)
 except Exception: return None
 out=p.stdout
 idx=out.find('(S')
 if idx<0: return None
 s=out[idx:]; depth=0; end=None
 for i,ch in enumerate(s):
  if ch=='(': depth+=1
  elif ch==')':
   depth-=1
   if depth==0: end=i+1; break
 return s[:end] if end else None
def clauses(q):
 parts=[x.strip() for x in re.split(r'(?<=[.?!])\s+',q) if x.strip()]
 return parts if parts else [q]
def run(path,out,jobs=16):
 rows=[json.loads(l) for l in open(path) if l.strip()]
 sents=[]; owner=[]
 for i,d in enumerate(rows):
  for cl in clauses(d['question']):
   sents.append(cl); owner.append(i)
 t=time.time()
 with mp.Pool(jobs) as pool:
  res=pool.map(parse_clause,sents,chunksize=8)
 trees=[[] for _ in rows]
 for i,x in enumerate(res):
  if x: trees[owner[i]].append(x)
 with open(out,'w') as f:
  for d,ts in zip(rows,trees):
   f.write(json.dumps({'question':d['question'],'answer':d['answer'],'trees':ts},ensure_ascii=False)+'\n')
 print(path,'->',out,'clauses',len(sents),'parsed_clauses',sum(1 for x in res if x),'questions',sum(1 for t in trees if t),'/',len(rows),'sec',round(time.time()-t,1))
if __name__=='__main__':
 run(sys.argv[1],sys.argv[2])
