#!/usr/bin/env python3
"""从外部 teacher 轨迹只蒸馏正确且每步可重算的步骤。
输入 ext_llama_solver --save 的 JSONL；输出 steps JSONL/stats。"""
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
def steps(resp):
 out=[]
 resp=resp.replace('×','*').replace('÷','/').replace('−','-').replace('$','').replace(',','')
 for m in re.finditer(r'(-?\d[\d,]*(?:\.\d+)?(?:\s*[+\-*/]\s*-?\d[\d,]*(?:\.\d+)?)+)\s*=\s*(-?\d[\d,]*(?:\.\d+)?)',resp):
  lhs=m.group(1); rhs=float(m.group(2).replace(',',''))
  try: v=ev(lhs.replace(',',''))
  except Exception: continue
  if abs(v-rhs)<1e-6: out.append({'expr':lhs,'result':rhs})
 return out
def main():
 p=sys.argv[1]; out=open(sys.argv[2],'w') if len(sys.argv)>2 else sys.stdout
 n=keep=stepsn=0
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  n+=1
  if not d.get('pass'): continue
  ss=steps(d.get('response',''))
  if not ss: continue
  keep+=1; stepsn+=len(ss)
  out.write(json.dumps({'q':d['q'],'gold':d['gold'],'steps':ss},ensure_ascii=False)+'\n')
 print(json.dumps({'rows':n,'correct_kept':keep,'steps':stepsn}),file=sys.stderr)
if __name__=='__main__': main()
