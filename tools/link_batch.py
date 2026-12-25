#!/usr/bin/env python3
"""v0.16a Link Grammar 批处理：一次进程解析多句，按输出块切回。
句子需单行；! 会被当命令，先替换。"""
import re,subprocess,sys,json
def clean_sent(s):
 s=s.replace('\n',' ').replace('!','.').replace(';','.').strip()
 s=re.sub(r'\s+',' ',s)
 return s if s else '.'
def batch_parse(sents, timeout=120):
 sents=[clean_sent(s) for s in sents]
 if not sents: return []
 inp='\n'.join(sents)+'\n'
 try:
  p=subprocess.run(['link-parser','-graphics=0','-constituents=1','-limit=1'],input=inp,capture_output=True,text=True,timeout=timeout)
 except subprocess.TimeoutExpired:
  return [None]*len(sents)
 out=p.stdout
 # 只在 Found/No complete 开始收集；忽略启动 preamble
 blocks=[]; cur=None
 for line in out.splitlines():
  if line.startswith('Found ') or line.startswith('No complete linkages'):
   if cur is not None: blocks.append(cur)
   cur=[line]
  elif cur is not None:
   cur.append(line)
 if cur is not None: blocks.append(cur)
 res=[]
 for b in blocks:
  txt='\n'.join(b)
  if txt.startswith('No complete linkages'):
   res.append(None); continue
  idx=txt.find('(S')
  if idx<0:
   res.append(None); continue
  s=txt[idx:]; depth=0; end=None
  for i,ch in enumerate(s):
   if ch=='(': depth+=1
   elif ch==')':
    depth-=1
    if depth==0: end=i+1; break
  res.append(s[:end] if end else None)
 # 对齐：若数量不一致，按句子数补 None
 if len(res)!=len(sents):
  res=(res+[None]*len(sents))[:len(sents)]
 return res
def clauses(q):
 parts=[x.strip() for x in re.split(r'(?<=[.?!])\s+',q) if x.strip()]
 return parts if parts else [q]
if __name__=='__main__':
 # 自测
 r=batch_parse(['John has 3 apples.','The apples cost 6 dollars.'])
 print(len(r),[bool(x) for x in r])
