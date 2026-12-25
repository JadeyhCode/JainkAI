#!/usr/bin/env python3
"""v0.16a Link Grammar 前端：子句级 constituency 解析；统计覆盖率。"""
import json,re,subprocess,sys
def parse_clause(text):
 try:
  p=subprocess.run(['link-parser','-graphics=0','-constituents=1','-limit=1'],input=text+'\n',capture_output=True,text=True,timeout=10)
  out=p.stdout
  m=re.search(r'Found \d+ linkages.*?\n\(S',out,re.S)
  if not m: return None
  # 截取 (S ...) 到匹配括号
  s=out[out.find('(S'):]
  depth=0; end=None
  for i,ch in enumerate(s):
   if ch=='(': depth+=1
   elif ch==')':
    depth-=1
    if depth==0: end=i+1; break
  return s[:end] if end else None
 except Exception: return None
def clauses(q): return [x.strip() for x in re.split(r'(?<=[.?!;])\s+',q) if x.strip()]
def coverage(path):
 rows=[json.loads(l) for l in open(path) if l.strip()]; n=0; ok=0; qok=0
 for d in rows:
  n+=1; anyok=False
  for cl in clauses(d['question']):
   if parse_clause(cl):
    ok+=1; anyok=True
  if anyok: qok+=1
 print(path,'clauses_ok',ok,'questions_any',qok,'/',n)
if __name__=='__main__':
 for p in sys.argv[1:]: coverage(p)
