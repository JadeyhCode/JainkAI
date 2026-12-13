#!/usr/bin/env python3
"""外部开源 solver 对照：llama.cpp Qwen/Mistral，不进入核心。"""
import argparse,json,re,sys,time,urllib.request
PROMPT='''/no_think
Solve the grade-school math word problem. Show the arithmetic steps, then end with exactly one line:
Answer: <number>
Problem: %s'''
def ask(url,q,timeout=180,max_tokens=512):
 body=json.dumps({"messages":[{"role":"user","content":PROMPT%q}],"temperature":0,"max_tokens":max_tokens}).encode()
 req=urllib.request.Request(url.rstrip('/')+'/v1/chat/completions',data=body,headers={'Content-Type':'application/json'})
 with urllib.request.urlopen(req,timeout=timeout) as r: d=json.load(r)
 return d['choices'][0]['message']['content']
def num(s):
 m=re.findall(r'Answer:\s*(-?[\d,]+(?:\.\d+)?)',s,re.I)
 if not m: m=re.findall(r'-?[\d,]+(?:\.\d+)?',s)
 try: return float(m[-1].replace(',','')) if m else None
 except Exception: return None
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--url',default='http://127.0.0.1:18080'); ap.add_argument('--limit',type=int,default=200); a=ap.parse_args()
 rows=[json.loads(l) for l in open(a.test) if l.strip()][:a.limit]; ok=0;t=time.time()
 for i,d in enumerate(rows,1):
  try: out=ask(a.url,d['question'])
  except Exception as e: print('ERR',i,e); continue
  got=num(out); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  good=got is not None and abs(got-gold)<1e-6; ok+=good
  print(f"{i} {'PASS' if good else 'MISS'} got={got} gold={gold} sec={time.time()-t:.1f}",flush=True)
 print(json.dumps({'n':len(rows),'pass':ok,'rate':ok/len(rows) if rows else 0,'seconds':round(time.time()-t,1)}))
if __name__=='__main__': main()
