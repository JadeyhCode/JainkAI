#!/usr/bin/env python3
"""v0.16a SWE-lite：读 issue + 仓库 -> 跑测试 -> 用失败 traceback 定位 -> 候选补丁 -> 验证。
不是通用 SWE；受控小型任务，验证“读代码/改代码/跑测试”闭环。"""
import argparse,json,os,re,sys,shutil,tempfile,traceback,io

def run_tests(repo,tests):
 """纯 python 断言测试；不依赖 pytest。返回 (ok, fail, failures[traceback text])。"""
 for m in list(sys.modules):
  if m in ('calc','utils','strings'): del sys.modules[m]
 if repo not in sys.path: sys.path.insert(0,repo)
 ok=0; fails=[]
 for f in sorted(os.listdir(tests)):
  if not f.endswith('.py'): continue
  g={'__name__':'test','__file__':os.path.join(tests,f)}
  try:
   exec(compile(open(os.path.join(tests,f)).read(),f,'exec'),g)
  except Exception:
   fails.append(traceback.format_exc()); continue
  for k,v in list(g.items()):
   if k.startswith('test_') and callable(v):
    try: v(); ok+=1
    except Exception: fails.append(traceback.format_exc())
 return ok,len(fails),fails

def locate_failure(tb, repo):
 """从 traceback 找 repo 里的文件与函数名（跳过 harness 自身的帧）。"""
 nrepo=os.path.normpath(repo)
 for m in re.finditer(r'File "([^"]+)", line (\d+), in (\w+)', tb):
  path=os.path.normpath(m.group(1)); line=int(m.group(2)); func=m.group(3)
  if path.startswith(nrepo):
   return path,func
 return None,None

def func_range(text, name):
 m=re.search(r'^def '+re.escape(name)+r'\(.*?\):\n',text,re.M)
 if not m: return None
 start=m.start(); nxt=re.search(r'^def ',text[m.end():],re.M)
 end=m.end()+nxt.start() if nxt else len(text)
 return start,end

def candidate_patches(func_text, exc):
 """基于异常类型生成边界保护补丁。"""
 out=[]
 if 'ZeroDivisionError' in exc:
  # 在函数体开头加空值保护
  m=re.search(r'^def (\w+)\((.*?)\):\n',func_text,re.M)
  if m:
   args=[a.strip().split('=')[0] for a in m.group(2).split(',') if a.strip()]
   if args:
    guard=f'    if not {args[0]}:\n        return 0\n'
    out.append(func_text[:m.end()]+guard+func_text[m.end():])
 if 'IndexError' in exc:
  m=re.search(r'^def (\w+)\((.*?)\):\n',func_text,re.M)
  if m:
   args=[a.strip().split('=')[0] for a in m.group(2).split(',') if a.strip()]
   if args:
    guard=f'    if not {args[0]}:\n        return None\n'
    out.append(func_text[:m.end()]+guard+func_text[m.end():])
 return out

def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--repo',required=True); ap.add_argument('--tests',required=True); ap.add_argument('--issue',required=True); ap.add_argument('--apply',action='store_true'); a=ap.parse_args()
 issue=open(a.issue).read() if os.path.exists(a.issue) else a.issue
 tmp=tempfile.mkdtemp(prefix='swelite-'); shutil.copytree(a.repo,os.path.join(tmp,'repo')); shutil.copytree(a.tests,os.path.join(tmp,'tests'))
 repo=os.path.join(tmp,'repo'); tests=os.path.join(tmp,'tests')
 ok0,fail0,fails=run_tests(repo,tests)
 tried=0; fixes=[]
 for _round in range(8):
  if not fails: break
  progressed=False
  for tb in fails[:1]:
   path,func=locate_failure(tb,repo)
   if not path or not func: continue
   text=open(path).read(); rng=func_range(text,func)
   if not rng: continue
   start,end=rng; ftext=text[start:end]
   for patch in candidate_patches(ftext, tb):
    tried+=1
    open(path,'w').write(text[:start]+patch+text[end:])
    ok,fail,nfails=run_tests(repo,tests)
    if ok>ok0 or (fail<fail0 and ok>=ok0):
     fixes.append({'file':os.path.relpath(path,repo),'function':func,'before':[ok0,fail0],'after':[ok,fail]})
     ok0,fail0,fails=ok,fail,nfails; progressed=True; break
    open(path,'w').write(text)
   if progressed: break
  if not progressed: break
 print(json.dumps({'status':'fixed' if fixes else 'not_fixed','before':[ok0,fail0],'tried':tried,'fixes':fixes},ensure_ascii=False))
 shutil.rmtree(tmp,ignore_errors=True)
if __name__=='__main__': main()
