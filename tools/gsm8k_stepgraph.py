#!/usr/bin/env python3
"""v0.20 阶段3：步骤图 + 上下文->算子规则。
每个步骤解析表达式，标出操作数来自题干/前步/常量；输出规则统计。"""
import argparse, ast, json, re, collections, sys
OPS={ast.Add:"+",ast.Sub:"-",ast.Mult:"*",ast.Div:"/"}

def walk(e):
 if isinstance(e,ast.Expression): return walk(e.body)
 if isinstance(e,ast.BinOp): return (OPS.get(type(e.op),"?"), walk(e.left), walk(e.right))
 if isinstance(e,ast.UnaryOp) and isinstance(e.op,ast.USub): return ("neg",walk(e.operand))
 if isinstance(e,ast.Constant): return ("num",e.value)
 return ("?",)

def operands(expr, qnums, prev):
 e=ast.parse(expr,mode="eval").body
 out=[]
 for n in ast.walk(e):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   v=float(n.value)
   src="prev" if any(abs(v-p)<1e-9 for p in prev) else ("question" if any(abs(v-x)<1e-9 for x in qnums) else "literal")
   out.append((v,src))
 return out

def main():
 ap=argparse.ArgumentParser(); ap.add_argument("--steps",default="/mnt/models/v19/gsm8k_steps.jsonl"); ap.add_argument("--out",default="/mnt/models/v19/gsm8k_step_graph.jsonl")
 a=ap.parse_args(); groups=collections.defaultdict(list)
 for l in open(a.steps,encoding="utf-8"):
  d=json.loads(l); groups[d["qid"]].append(d)
 rules=collections.Counter(); edges=0; out=open(a.out,"w",encoding="utf-8")
 for qid,steps in groups.items():
  q=steps[0]["q"]; qnums=[float(x.replace(",","")) for x in re.findall(r"\d[\d,]*(?:\.\d+)?",q)]
  prev=[]
  for st in steps:
   _e=ast.parse(st["expr"],mode="eval").body
   op=OPS.get(type(_e.op),"?") if isinstance(_e,ast.BinOp) else "?"
   srcs=operands(st["expr"],qnums,prev)
   for v,src in srcs: edges+=1
   ctx=re.sub(r"\d+(?:\.\d+)?","N",st["ctx"].lower()); words=re.findall(r"[a-z]+",ctx)
   key=" ".join(words[-5:]); rules[(key,op)]+=1
   out.write(json.dumps({"qid":qid,"step":st["step"],"expr":st["expr"],"result":st["result"],"op":op,"operands":srcs},ensure_ascii=False)+"\n")
   prev.append(float(st["result"]))
 out.close()
 top=[{"ctx":k[0],"op":k[1],"n":n} for k,n in rules.most_common(20)]
 print(json.dumps({"questions":len(groups),"steps":sum(len(v) for v in groups.values()),"edges":edges,"rules":len(rules),"top":top},ensure_ascii=False))
 return 0
if __name__=="__main__": raise SystemExit(main())
