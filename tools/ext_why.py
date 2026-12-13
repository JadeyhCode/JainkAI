#!/usr/bin/env python3
"""v0.29 让记忆知道为什么：给外部模型已知答案，要求反推可执行步骤。
只保存响应；后续步骤可重算才入图。"""
import json,re,sys,time,urllib.request
PROMPT='''/no_think
The answer to the problem is known: %s.
Explain WHY that answer is correct by showing the arithmetic steps that derive it from the quantities in the problem. Do not just restate the answer.
Problem: %s
'''
def ask(url,q,ans):
 body=json.dumps({"messages":[{"role":"user","content":PROMPT%(ans,q)}],"temperature":0,"max_tokens":512}).encode()
 req=urllib.request.Request(url.rstrip('/')+'/v1/chat/completions',data=body,headers={'Content-Type':'application/json'})
 with urllib.request.urlopen(req,timeout=180) as r: return json.load(r)['choices'][0]['message']['content']
def main():
 mem=sys.argv[1]; out=sys.argv[2]; url=sys.argv[3] if len(sys.argv)>3 else 'http://127.0.0.1:18081'
 f=open(out,'w'); n=0; t=time.time()
 for l in open(mem):
  d=json.loads(l); n+=1
  try: resp=ask(url,d['q'],d['a'])
  except Exception as e: print('ERR',n,e); continue
  f.write(json.dumps({'q':d['q'],'gold':d['a'],'pass':True,'response':resp},ensure_ascii=False)+'\n'); f.flush()
  print(n,'ok',round(time.time()-t,1),flush=True)
 f.close(); print(json.dumps({'n':n,'seconds':round(time.time()-t,1)}))
if __name__=='__main__': main()
