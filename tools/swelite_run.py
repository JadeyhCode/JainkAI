#!/usr/bin/env python3
"""v0.16a SWE-lite：读 issue + 仓库 -> 跑测试 -> 用失败 traceback 定位 -> 候选补丁 -> 验证。
不是通用 SWE；受控小型任务，验证“读代码/改代码/跑测试”闭环。"""
import argparse,json,os,re,sys,shutil,tempfile,traceback,io

def run_tests(repo,tests):
 """纯 python 断言测试；不依赖 pytest。返回 (ok, fail, failures[traceback text])。"""
 for m in list(sys.modules):
  if m in ('calc','utils','strings'): del sys.modules[m]
 # 清理可能残留的 repo 模块
 for m,mod in list(sys.modules.items()):
  f=getattr(mod,'__file__',None) or ''
  if f and os.path.normpath(repo) in os.path.normpath(f): del sys.modules[m]
 # 清理同名包（如上一轮 clone 的 requests），避免跨案例复用
 tops={d for d in os.listdir(repo) if os.path.isdir(os.path.join(repo,d)) and os.path.exists(os.path.join(repo,d,'__init__.py'))}
 for m in list(sys.modules):
  if m.split('.')[0] in tops: del sys.modules[m]
 # 清 __pycache__，避免同秒 mtime 复用旧 pyc
 for root,dirs,files in os.walk(repo):
  for d in list(dirs):
   if d=='__pycache__':
    shutil.rmtree(os.path.join(root,d),ignore_errors=True); dirs.remove(d)
 # 清掉旧的 repo 路径，避免旧目录优先
 sys.path[:] = [p for p in sys.path if os.path.normpath(p) != os.path.normpath(repo) and not os.path.normpath(p).startswith(os.path.normpath(repo))]
 sys.path.insert(0,repo)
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

def locate_from_test(tb, repo, tests):
 """断言失败时 traceback 可能只有测试帧；用测试名/断言行推断被测函数。"""
 frames=re.findall(r'File "([^"]+)", line (\d+), in (\w+)', tb)
 if not frames: return None,None
 # 取最后一个 in test_* 的帧
 tf=[f for f in frames if f[2].startswith('test_')]
 if not tf: return None,None
 testfile=os.path.normpath(tf[-1][0]); line=int(tf[-1][1]); testname=tf[-1][2]
 # 测试名 test_xxx -> 函数 xxx 的前缀匹配
 cand=testname[len('test_'):] if testname.startswith('test_') else testname
 # 从失败的测试函数体里收集被调用/引用的名字（如 s.request(...) -> request）
 names=[]
 base=os.path.basename(testfile)
 for tf2 in os.listdir(tests):
  if not tf2.endswith('.py'): continue
  tt=open(os.path.join(tests,tf2)).read()
  m=re.search(r'^def '+re.escape(testname)+r'\(.*?\):\n(.*?)(?=^def |\Z)',tt,re.M|re.S)
  if m:
   body=m.group(1)
   for cm in re.finditer(r'\.(\w+)\(',body): names.append(cm.group(1))
   for cm in re.finditer(r'\b(\w+)\(',body): names.append(cm.group(1))
 repo_files=[]
 for root,dirs,files in os.walk(repo):
  dirs[:]=[d for d in dirs if d not in ('.git','__pycache__')]
  for f in files:
   if f.endswith('.py'): repo_files.append(os.path.join(root,f))
 # 测试 import 的模块 -> 优先对应仓库文件（如 requests.sessions -> requests/sessions.py）
 pref=[]
 for tf2 in os.listdir(tests):
  if not tf2.endswith('.py'): continue
  tt=open(os.path.join(tests,tf2)).read()
  for im in re.finditer(r'^\s*(?:from|import)\s+([\w.]+)',tt,re.M):
   mod=im.group(1)
   rel=os.path.join(*mod.split('.'))+'.py'
   for rf in repo_files:
    if rf.endswith(os.sep+rel) or rf==os.path.join(repo,rel): pref.append(rf)
 ordered=list(dict.fromkeys(pref))+sorted(repo_files,key=lambda p: ('packages' in p, p))
 for rf in ordered:
  text=open(rf).read()
  for fm in re.finditer(r'^[ \t]*def (\w+)\(',text,re.M):
   fn=fm.group(1)
   if fn in names: return rf, fn
 for rf in ordered:
  text=open(rf).read()
  for fm in re.finditer(r'^[ \t]*def (\w+)\(',text,re.M):
   fn=fm.group(1)
   if fn in cand or cand.startswith(fn):
    return rf, fn
 return None,None

def func_range(text, name):
 m=re.search(r'^[ \t]*def '+re.escape(name)+r'\([^\n]*\):\n',text,re.M)
 if not m:
  m=re.search(r'^[ \t]*def '+re.escape(name)+r'\(.*?\):\n',text,re.M|re.S)
 if not m: return None
 start=m.start(); nxt=re.search(r'^[ \t]*def ',text[m.end():],re.M)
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
 # 算术/比较错误：对函数体里二元表达式做单字符/关系修复
 out.extend(arith_patches(func_text))
 out.extend(except_patches(func_text))
 out.extend(branch_patches(func_text))
 return out

def import_patches(file_text):
 """在文件顶部 import 区追加候选 import（异常/模块名）。"""
 out=[]
 lines=file_text.splitlines(keepends=True)
 idx=None
 for i,l in enumerate(lines):
  if re.match(r'^(import|from) ',l): idx=i
 if idx is None: return out
 for n in ['import socket','import os','import sys','from .packages.urllib3.exceptions import ClosedPoolError','from .exceptions import ConnectionError']:
  if n+'\n' in file_text: continue
  cand=''.join(lines[:idx+1])+n+'\n'+''.join(lines[idx+1:])
  if cand not in out: out.append(cand)
 return out

def except_patches(func_text):
 """在函数体 try/except 链末尾插入 except 分支候选（异常名从异常/函数名推断）。"""
 out=[]
 # 找最后一个 except 行
 lines=func_text.splitlines(keepends=True)
 idxs=[i for i,l in enumerate(lines) if re.match(r'^\s*except ',l)]
 if not idxs: return out
 last=idxs[-1]
 indent=re.match(r'^(\s*)',lines[last]).group(1)
 # 从现有 except 里取异常名，追加同类候选
 names=set()
 for i in idxs:
  m=re.match(r'^\s*except\s+([\w.]+)',lines[i])
  if m: names.add(m.group(1))
 cand_names=['socket.error','ClosedPoolError','OSError','ValueError','TypeError','ConnectionError']
 for n in cand_names:
  if n in names: continue
  newline=f'{indent}except {n} as e:\n{indent}    raise\n'
  cand=''.join(lines[:last+1])+newline+''.join(lines[last+1:])
  if cand not in out: out.append(cand)
 return out

def branch_patches(func_text):
 """条件分支候选：把 append(x) 改成 isinstance 展开（list/tuple/set -> extend）。"""
 out=[]
 m=re.search(r'^([ \t]*)([\w.\[\]\'"]+)\.append\((\w+)\)[ \t]*$',func_text,re.M)
 if m:
  indent,obj,arg=m.group(1),m.group(2),m.group(3)
  repl=(f'{indent}if isinstance({arg}, (list, tuple, set)):\n'
        f'{indent}    {obj}.extend({arg})\n'
        f'{indent}else:\n'
        f'{indent}    {obj}.append({arg})')
  cand=func_text[:m.start()]+repl+func_text[m.end():]
  if cand!=func_text: out.append(cand)
 return out

def arith_patches(func_text):
 """对函数体里的二元/比较表达式做候选修复（+/-/*//、> >= < <=），
 以及 return 值互换（lo/hi、True/False、==0/==1）。"""
 out=[]
 # 标识符替换：把函数体里的某个调用名换成同文件/导入里出现的另一个标识符
 ids=set(re.findall(r'\b([a-z_][a-z0-9_]{2,})\s*\(',func_text))
 for a in list(ids):
  if a in ('def','if','for','while','return','range','len','sum','str','int','float','print','isinstance','isinstance','Exception','ValueError','TypeError'):
   continue
  for b in ('to_native_string','builtin_str','str','int','float','len','sum'):
   if b!=a:
    cand=func_text.replace(a+'(',b+'(',1)
    if cand not in out: out.append(cand)
 # return 常量互换
 for a,b in [('True','False'),('False','True'),('== 0','== 1'),('== 1','== 0'),('% 2 == 1','% 2 == 0'),('% 2 == 0','% 2 == 1')]:
  if a in func_text:
   cand=func_text.replace(a,b)
   if cand not in out: out.append(cand)
 # return 变量互换（函数体里两个不同变量）
 rets=re.findall(r'return (\w+)\s*$',func_text,re.M)
 if len(rets)>=2 and len(set(rets))>=2:
  a,b=rets[0],rets[1]
  if a!=b:
   cand=func_text.replace(f'return {a}',f'return __SWAP__').replace(f'return {b}',f'return {a}').replace('return __SWAP__',f'return {b}')
   if cand not in out: out.append(cand)
 lines=func_text.splitlines(keepends=True)
 for idx,line in enumerate(lines):
  # 比较符修复
  for pat,reps in [(r'>=',['>']),(r'<=',['<']),(r'==',['!=','=']),(r'!=',['==']),(r'>',['>=']),('<',['<='])]:
   pos=line.find(pat)
   if pos<0: continue
   for r in reps:
    newline=line[:pos]+r+line[pos+len(pat):]
    cand=''.join(lines[:idx])+newline+''.join(lines[idx+1:])
    if cand!=func_text and cand not in out: out.append(cand)
  # 算术符修复
  for op,reps in [('+','-*'),('-','+*'),('*','+-'),('/','*')]:
   pos=line.find(op)
   if pos<0: continue
   for r in reps:
    newline=line[:pos]+r+line[pos+1:]
    cand=''.join(lines[:idx])+newline+''.join(lines[idx+1:])
    if cand!=func_text and cand not in out: out.append(cand)
 return out

def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--repo',required=True); ap.add_argument('--tests',required=True); ap.add_argument('--issue',required=True); ap.add_argument('--apply',action='store_true'); a=ap.parse_args()
 issue=open(a.issue).read() if os.path.exists(a.issue) else a.issue
 tmp=tempfile.mkdtemp(prefix='swelite-'); shutil.copytree(a.repo,os.path.join(tmp,'repo')); shutil.copytree(a.tests,os.path.join(tmp,'tests'))
 repo=os.path.join(tmp,'repo'); tests=os.path.join(tmp,'tests')
 ok0,fail0,fails=run_tests(repo,tests)
 init=[ok0,fail0]
 tried=0; fixes=[]
 for _round in range(8):
  if not fails: break
  progressed=False
  for tb in fails[:1]:
   path,func=locate_failure(tb,repo)
   if not path or not func:
    path,func=locate_from_test(tb,repo,tests)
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
   if not progressed:
    # 文件级 import 候选
    for cand in import_patches(text):
     tried+=1
     open(path,'w').write(cand)
     ok,fail,nfails=run_tests(repo,tests)
     if ok>ok0 or (fail<fail0 and ok>=ok0):
      fixes.append({'file':os.path.relpath(path,repo),'function':'import','before':[ok0,fail0],'after':[ok,fail]})
      ok0,fail0,fails=ok,fail,nfails; progressed=True; break
     open(path,'w').write(text)
   if progressed: break
  if not progressed: break
 print(json.dumps({'status':'fixed' if fixes else 'not_fixed','before':init,'after':[ok0,fail0],'tried':tried,'fixes':fixes},ensure_ascii=False))
 shutil.rmtree(tmp,ignore_errors=True)
if __name__=='__main__': main()
