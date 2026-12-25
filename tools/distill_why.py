#!/usr/bin/env python3
"""v0.29 why 过滤：步骤常量必须来自题干数字或前一步结果，且算术可重算。"""
import ast,json,re,sys
OPS={ast.Add:lambda a,b:a+b,ast.Sub:lambda a,b:a-b,ast.Mult:lambda a,b:a*b,ast.Div:lambda a,b:a/b}
def ev(s):
 def f(n):
  if isinstance(n,ast.Expression): return f(n.body)
  if isinstance(n,ast.BinOp) and type(n.op) in OPS: return OPS[type(n.op)](f(n.left),f(n.right))
  if isinstance(n,ast.UnaryOp) and isinstance(n.op,ast.USub): return -f(n.operand)
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)): return n.value
  raise ValueError
 return f(ast.parse(s,mode='eval'))
def main():
 p=sys.argv[1]; out=open(sys.argv[2],'w'); n=k=0
 for l in open(p):
  d=json.loads(l); n+=1; qn=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',d['q'])]
  resp=d.get('response','').replace('×','*').replace('÷','/').replace('$','').replace(',','')
  resp=re.sub(r'\\text\{[^}]*\}','',resp)
  allowed=set(qn)
  for a in list(qn):
   for b in list(qn):
    if b: allowed.update([a+b,a-b,a*b,a/b])
  steps=[]; prev=[]
  for m in re.finditer(r'(-?\d[\d.]*(?:\s*[+\-*/]\s*-?\d[\d.]*)+)\s*=\s*(-?\d[\d.]*)',resp):
   lhs=m.group(1)
   try: rhs=float(m.group(2).rstrip('.'))
   except Exception: continue
   try: v=ev(lhs)
   except Exception: continue
   if abs(v-rhs)>1e-6: continue
   consts=[float(x) for x in re.findall(r'\d[\d.]*',lhs)]
   ok=all(any(abs(c-x)<1e-9 for x in allowed) or any(abs(c-x)<1e-9 for x in prev) for c in consts)
   if not ok: continue
   steps.append({'expr':lhs,'result':rhs}); prev.append(rhs)
  if steps:
   k+=1; out.write(json.dumps({'q':d['q'],'gold':d['gold'],'steps':steps},ensure_ascii=False)+'\n')
 out.close(); print(json.dumps({'rows':n,'kept':k}))
if __name__=='__main__': main()
