#!/usr/bin/env python3
"""v0.20 阶段1：把 GSM8K 答案的 <<expr=result>> 抽成步骤语料。
输入训练/评测 JSONL；输出 steps.jsonl + 统计。不用于把测试答案写进知识账本。"""
import argparse, ast, json, re, sys
OPS={ast.Add:lambda a,b:a+b,ast.Sub:lambda a,b:a-b,ast.Mult:lambda a,b:a*b,ast.Div:lambda a,b:a/b,ast.USub:lambda a:-a}
def ev(s):
 s=s.replace(',','').replace('$','').strip()
 def f(n):
  if isinstance(n,ast.Expression): return f(n.body)
  if isinstance(n,ast.BinOp) and type(n.op) in OPS: return OPS[type(n.op)](f(n.left),f(n.right))
  if isinstance(n,ast.UnaryOp) and type(n.op) is ast.USub: return -f(n.operand)
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)): return n.value
  raise ValueError
 return f(ast.parse(s,mode='eval'))
def main():
 ap=argparse.ArgumentParser(); ap.add_argument("inputs",nargs="+"); ap.add_argument("--out",default="/mnt/models/v19/gsm8k_steps.jsonl")
 a=ap.parse_args(); out=open(a.out,"w",encoding="utf-8"); nq=ns=0; miss=0
 for p in a.inputs:
  for line in open(p,encoding="utf-8"):
   try: d=json.loads(line)
   except: continue
   q=d.get("question",""); ans=d.get("answer",""); nq+=1
   # 按句子切，保留 <<>> 前上下文
   for idx,m in enumerate(re.finditer(r"<<([^>]+)=([^>]+)>>",ans)):
    expr=m.group(1); res=m.group(2)
    left=ans[:m.start()].replace("\n"," ")
    ctx=left.split(". ")[-1].strip()[:300]
    try: val=ev(expr)
    except Exception: miss+=1; continue
    try: want=float(res.replace(",","").replace("$",""))
    except Exception: continue
    if abs(val-want)>1e-6: miss+=1; continue
    out.write(json.dumps({"qid":d.get("id",nq),"q":q,"step":idx,"ctx":ctx,"expr":expr,"result":val},ensure_ascii=False)+"\n"); ns+=1
 out.close(); print(json.dumps({"questions":nq,"steps":ns,"bad":miss,"out":a.out}))
 return 0
if __name__=="__main__": raise SystemExit(main())
