#!/usr/bin/env python3
"""v0.16a SWE-lite 原型：读 issue + 仓库文件 -> 定位函数 -> 生成候选补丁 -> 跑隐藏测试。
不是通用 SWE；只做受控小型任务，验证“读代码/改代码/跑测试”闭环。"""
import argparse,json,os,re,subprocess,sys,shutil,tempfile
def find_functions(text):
 out=[]
 for m in re.finditer(r'^def (\w+)\(',text,re.M):
  name=m.group(1); start=m.start(); end=len(text)
  nxt=re.search(r'^def ',text[m.end():],re.M)
  if nxt: end=m.end()+nxt.start()
  out.append((name,text[start:end]))
 return out
def guess_fix(issue,funcs):
 """非常小的规则：issue 提到 empty/zero 且函数名含 mean -> 加空列表保护。"""
 low=issue.lower()
 cands=[]
 for name,body in funcs:
  if ('empty' in low or 'zero' in low or 'division' in low) and 'mean' in name:
   if 'if not' not in body:
    fixed=body.replace('def mean(xs):\n', 'def mean(xs):\n    if not xs:\n        return 0\n',1)
    cands.append((name,fixed))
 return cands
def run_tests(repo,tests):
 """纯 python 断言测试；不依赖 pytest。"""
 ok=0;fail=0
 for m in list(sys.modules):
  if m in ('calc',): del sys.modules[m]
 if repo not in sys.path: sys.path.insert(0,repo)
 for f in sorted(os.listdir(tests)):
  if not f.endswith('.py'): continue
  code=open(os.path.join(tests,f)).read()
  code=code.replace("import calc","import calc")
  g={'__name__':'test','__file__':os.path.join(tests,f)}
  try:
   exec(compile(code,f,'exec'),g)
   for k,v in list(g.items()):
    if k.startswith('test_') and callable(v):
     try: v(); ok+=1
     except Exception: fail+=1
  except Exception: fail+=1
 return ok,fail
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--repo',required=True); ap.add_argument('--tests',required=True); ap.add_argument('--issue',required=True); ap.add_argument('--apply',action='store_true'); a=ap.parse_args()
 issue=open(a.issue).read() if os.path.exists(a.issue) else a.issue
 tmp=tempfile.mkdtemp(prefix='swelite-'); shutil.copytree(a.repo,os.path.join(tmp,'repo')); shutil.copytree(a.tests,os.path.join(tmp,'tests'))
 repo=os.path.join(tmp,'repo'); tests=os.path.join(tmp,'tests')
 before=run_tests(repo,tests)
 fixed=0
 for f in sorted(os.listdir(repo)):
  if not f.endswith('.py'): continue
  p=os.path.join(repo,f); text=open(p).read()
  for name,newbody in guess_fix(issue,find_functions(text)):
   old=dict(find_functions(text))[name]
   open(p,'w').write(text.replace(old,newbody,1))
   after=run_tests(repo,tests)
   if after[1]<before[1] and after[0]>before[0]:
    fixed=1; print(json.dumps({'status':'fixed','file':f,'function':name,'before':before,'after':after})); break
   open(p,'w').write(text)
  if fixed: break
 if not fixed: print(json.dumps({'status':'not_fixed','before':before,'candidates':len(guess_fix(issue,[x for f in os.listdir(repo) if f.endswith('.py') for x in find_functions(open(os.path.join(repo,f)).read())]))}))
 shutil.rmtree(tmp,ignore_errors=True)
if __name__=='__main__': main()
