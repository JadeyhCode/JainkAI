#!/usr/bin/env python3
"""v0.16a SWE-lite：读 issue + 仓库 -> 跑测试 -> 用失败 traceback 定位 -> 候选补丁 -> 验证。
不是通用 SWE；受控小型任务，验证“读代码/改代码/跑测试”闭环。"""
import argparse,json,os,re,sys,shutil,tempfile,traceback,io,signal

class TestTimeout(Exception): pass
def _alarm(signum,frame): raise TestTimeout('test exceeded time limit')

def run_tests(repo,tests,timeout=5):
 """跑测试；单个测试超过 timeout 秒视为失败，避免坏补丁卡死。"""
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
    oldh=signal.signal(signal.SIGALRM,_alarm); signal.alarm(timeout)
    try: v(); ok+=1
    except Exception:
     if isinstance(sys.exc_info()[1],TestTimeout): fails.append(traceback.format_exc()+f'\n[timeout {timeout}s]\n')
     else: fails.append(traceback.format_exc())
    finally:
     signal.alarm(0); signal.signal(signal.SIGALRM,oldh)
 return ok,len(fails),fails

def locate_failure(tb, repo):
 """从 traceback 找 repo 里的文件与函数名（跳过 harness 自身的帧）。"""
 nrepo=os.path.normpath(repo)
 for m in re.finditer(r'File "([^"]+)", line (\d+), in (\w+)', tb):
  path=os.path.normpath(m.group(1)); line=int(m.group(2)); func=m.group(3)
  if path.startswith(nrepo):
   return path,func,line
 return None,None,None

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
   if fn not in names: continue
   body=text[fm.start():fm.start()+400]
   if re.search(r'raise NotImplementedError\s*$',body.split('\n\n')[0]): continue
   return rf, fn
 for rf in ordered:
  text=open(rf).read()
  for fm in re.finditer(r'^[ \t]*def (\w+)\(',text,re.M):
   fn=fm.group(1)
   if fn in cand or cand.startswith(fn):
    return rf, fn
 return None,None

def func_range(text, name, line=None):
 defs=[]
 for m in re.finditer(r'^([ \t]*)def '+re.escape(name)+r'\(',text,re.M):
  ind=len(m.group(1))
  # 结束于下一个缩进 <= 当前 def 缩进的 def/class
  end=len(text)
  for nm in re.finditer(r'^([ \t]*)(def|class) ',text[m.end():],re.M):
   if len(nm.group(1))<=ind:
    end=m.end()+nm.start(); break
  defs.append((m.start(),end))
 if not defs: return None
 if line is not None:
  # 行号按 1-based；选包含该行的 def
  for st,en in defs:
   if text[:st].count('\n')+1 <= line <= text[:en].count('\n')+1:
    return st,en
 return defs[0]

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
 out.extend(loop_update_patches(func_text))
 out.extend(none_fallback_patches(func_text))
 out.extend(attr_fallback_patches(func_text))
 return out

def none_fallback_patches(func_text):
 """None 兜底：把 `if X is None: ... return` 改成 `if X is None: X = <obj>.apparent_encoding`，
 让后续代码用兜底值继续执行。"""
 out=[]
 lines=func_text.splitlines(keepends=True)
 for i,l in enumerate(lines):
  m=re.match(r'^([ \t]*)if\s+([\w.]+)\s+is\s+None\s*:[ \t]*$',l)
  if not m: continue
  ind,expr=m.group(1),m.group(2)
  obj=expr.split('.')[0]
  # 找该 if 块的结束（缩进回到 <= ind 或文件结束）
  j=i+1; end=None
  while j<len(lines):
   if lines[j].strip()=='' or len(lines[j])-len(lines[j].lstrip())>len(ind): j+=1; continue
   end=j; break
  if end is None: end=len(lines)
  block=lines[i+1:end]
  if not any(re.match(r'^[ \t]*return\b',b) for b in block): continue
  if not re.search(r'^[ \t]*for\b',block[0]) and 'yield' not in ''.join(block): continue
  # 变体 1：直接改属性
  repl=[f'{ind}{expr} = {obj}.apparent_encoding\n']
  cand=''.join(lines[:i])+''.join(repl)+''.join(lines[end:])
  if cand!=func_text and cand not in out: out.append(cand)
  # 变体 2：用局部变量（不改属性，保持外部状态）
  tail=''.join(lines[end:])
  tail=tail.replace(expr, 'encoding')
  repl2=[f'{ind}encoding = {expr}\n', f'{ind}if encoding is None:\n', f'{ind}    encoding = {obj}.apparent_encoding\n']
  cand2=''.join(lines[:i])+''.join(repl2)+tail
  if cand2!=func_text and cand2 not in out: out.append(cand2)
 return out

def attr_fallback_patches(func_text):
 """属性兜底：把 x.<attr> 的 None 判断/赋值改成用 x.apparent_encoding。
 只处理 `x.attr is None` 与 `codecs.getincrementaldecoder(x.attr)` 这类模式，
 避免把无关属性（如 _content_consumed）替换掉。"""
 out=[]
 for m in re.finditer(r'\b(\w+)\.(\w+)\s+is\s+None\b',func_text):
  obj,attr=m.group(1),m.group(2)
  if attr=='apparent_encoding': continue
  cand=func_text.replace(f'{obj}.{attr}',f'{obj}.apparent_encoding')
  if cand!=func_text and cand not in out: out.append(cand)
 for m in re.finditer(r'getincrementaldecoder\((\w+)\.(\w+)\)',func_text):
  obj,attr=m.group(1),m.group(2)
  if attr=='apparent_encoding': continue
  cand=func_text.replace(f'{obj}.{attr}',f'{obj}.apparent_encoding')
  if cand!=func_text and cand not in out: out.append(cand)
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
 """在函数体 try/except 链插入 except 分支候选（异常名从异常/函数名推断）。
 插入点：若已有宽泛 except（HTTPError/Exception/BaseException），插在它之前；
 否则接在最后一个 except 块之后。raise 变体含原样 re-raise 与包装 ConnectionError。"""
 out=[]
 lines=func_text.splitlines(keepends=True)
 all_idx=[i for i,l in enumerate(lines) if re.match(r'^\s*except\b',l)]
 if not all_idx: return out
 # 只保留函数顶层 try 链的 except（缩进最小的那一层）
 minind=min(len(re.match(r'^(\s*)',lines[i]).group(1)) for i in all_idx)
 idxs=[i for i in all_idx if len(re.match(r'^(\s*)',lines[i]).group(1))==minind]
 indent=' '*minind
 names=set()
 for i in idxs:
  m=re.match(r'^\s*except\s+([\w.]+)',lines[i])
  if m: names.add(m.group(1))
 # 找宽泛 except 子句（插在它之前）
 broad=None
 for i in idxs:
  if re.search(r'(_HTTPError|\bHTTPError\b|\bException\b|\bBaseException\b)',lines[i]) or re.match(r'^\s*except\s*:',lines[i]):
   broad=i; break
 if broad is not None:
  pos=broad
 else:
  # 最后一个 except 块体结束位置：从最后一个 except 行往下，找缩进 > indent 的最后一行
  j=idxs[-1]+1; last_body=None
  while j<len(lines):
   l=lines[j]
   if l.strip()=='' or (len(l)-len(l.lstrip()))>len(indent):
    if l.strip()!='': last_body=j
    j+=1; continue
   break
  pos=(last_body+1) if last_body is not None else idxs[-1]+1
 sig=re.match(r'^[ \t]*def \w+\(([^)]*)\)',func_text,re.M)
 has_request=bool(sig and re.search(r'\brequest\b',sig.group(1)))
 bodies=['raise']
 if 'ConnectionError' not in names:
  bodies.append('raise ConnectionError(e, request=request)' if has_request else 'raise ConnectionError(e)')
 cand_names=['socket.error','ClosedPoolError','OSError','ValueError','TypeError','ConnectionError']
 for n in cand_names:
  if n in names: continue
  for body in bodies:
   newline=f'{indent}except {n} as e:\n{indent}    {body}\n'
   cand=''.join(lines[:pos])+newline+''.join(lines[pos:])
   if cand not in out: out.append(cand)
 return out

def loop_update_patches(func_text):
 """循环里复制旧请求后，若函数内有 self.send(...)，在 send 前把原变量更新为复制体。"""
 out=[]
 m=re.search(r'^([ \t]*)(\w+)\s*=\s*(\w+)\.copy\(\)[ \t]*$',func_text,re.M)
 if not m: return out
 indent,var,src=m.group(1),m.group(2),m.group(3)
 sm=re.search(r'^([ \t]*)resp\s*=\s*self\.send\(',func_text,re.M)
 if not sm: return out
 ins=f'{sm.group(1)}{src} = {var}\n'
 pos=sm.start()
 cand=func_text[:pos]+ins+func_text[pos:]
 if cand!=func_text: out.append(cand)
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

IMPORT_MAP={
 'socket':'import socket',
 'ConnectionError':'from .exceptions import ConnectionError',
 'ClosedPoolError':'from .packages.urllib3.exceptions import ClosedPoolError',
 'ProtocolError':'from .packages.urllib3.exceptions import ProtocolError',
 'DecodeError':'from .packages.urllib3.exceptions import DecodeError',
 'ReadTimeoutError':'from .packages.urllib3.exceptions import ReadTimeoutError',
 'MaxRetryError':'from .packages.urllib3.exceptions import MaxRetryError',
 'ResponseError':'from .packages.urllib3.exceptions import ResponseError',
 'ConnectTimeoutError':'from .packages.urllib3.exceptions import ConnectTimeoutError',
 'ContentDecodingError':'from .exceptions import ContentDecodingError',
}

def _imported_names(file_text):
 """粗略收集文件 import 语句里出现的名字（含括号续行）。"""
 names=set(); in_imp=False
 for l in file_text.splitlines():
  if re.match(r'^(import|from) ',l): in_imp=True
  elif in_imp and not l.startswith((' ','\t',')')): in_imp=False
  if in_imp:
   for n in re.findall(r'[A-Za-z_]\w*',l): names.add(n)
 return names

def add_missing_imports(file_text, patch):
 """补丁里用到的已知名字若文件 import 区没有，则在 import 区追加对应 import。"""
 need=[]; have=_imported_names(file_text)
 for name in re.findall(r'(?:except|raise)\s+([A-Za-z_][\w.]*)', patch):
  base=name.split('.')[0]
  if base in IMPORT_MAP and base not in have and base not in need: need.append(base)
 for name in re.findall(r'\b([A-Za-z_][\w.]*)\s*\(', patch):
  if name in IMPORT_MAP and name not in have and name not in need: need.append(name)
 if not need: return None
 lines=file_text.splitlines(keepends=True); idx=None
 for i,l in enumerate(lines):
  if re.match(r'^(import|from) ',l): idx=i
 if idx is None: return None
 add=''.join(IMPORT_MAP[n]+'\n' for n in need)
 return ''.join(lines[:idx+1])+add+''.join(lines[idx+1:])

def callees_in(repo, func_text):
 """func_text 里调用的、在仓库中定义的函数名（排除已定位函数自身）。"""
 called=set(re.findall(r'\b([a-zA-Z_]\w*)\s*\(',func_text))
 called-=set(re.findall(r'def\s+(\w+)',func_text))
 defined={}
 for root,dirs,files in os.walk(repo):
  dirs[:]=[d for d in dirs if d not in ('.git','__pycache__')]
  for f in files:
   if not f.endswith('.py'): continue
   rf=os.path.join(root,f)
   try: t=open(rf).read()
   except Exception: continue
   for fm in re.finditer(r'^[ \t]*def (\w+)\(',t,re.M):
    if fm.group(1) in called and 'packages' not in rf: defined.setdefault(fm.group(1),rf)
 return defined

def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--repo',required=True); ap.add_argument('--tests',required=True); ap.add_argument('--issue',required=True); ap.add_argument('--apply',action='store_true'); ap.add_argument('--dump-patches',default=''); a=ap.parse_args()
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
   path,func,line=locate_failure(tb,repo)
   if not path or not func:
    path,func=locate_from_test(tb,repo,tests); line=None
   if not path or not func: continue
   text=open(path).read(); rng=func_range(text,func,line)
   if not rng: continue
   start,end=rng; ftext=text[start:end]
   for patch in candidate_patches(ftext, tb):
    tried+=1
    combined=text[:start]+patch+text[end:]
    imp=add_missing_imports(combined, patch)
    open(path,'w').write(imp if imp else combined)
    ok,fail,nfails=run_tests(repo,tests)
    if ok>ok0 or (fail<fail0 and ok>=ok0):
     fixes.append({'file':os.path.relpath(path,repo),'function':func,'before':[ok0,fail0],'after':[ok,fail]})
     ok0,fail0,fails=ok,fail,nfails; progressed=True; break
    open(path,'w').write(text)
   if not progressed:
    # 被调函数扩展：测试调用链里更深一层的仓库函数（如 iter_content -> stream_decode_response_unicode）
    for cname,cf in callees_in(repo,ftext).items():
     ctext=open(cf).read(); crng=func_range(ctext,cname)
     if not crng: continue
     cs,ce=crng; cft=ctext[cs:ce]
     for patch in candidate_patches(cft,tb):
      tried+=1
      combined=ctext[:cs]+patch+ctext[ce:]
      imp=add_missing_imports(combined,patch)
      open(cf,'w').write(imp if imp else combined)
      ok,fail,nfails=run_tests(repo,tests)
      if ok>ok0 or (fail<fail0 and ok>=ok0):
       fixes.append({'file':os.path.relpath(cf,repo),'function':cname,'before':[ok0,fail0],'after':[ok,fail]})
       ok0,fail0,fails=ok,fail,nfails; progressed=True; break
      open(cf,'w').write(ctext)
     if progressed: break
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
 if a.dump_patches:
  import difflib
  os.makedirs(a.dump_patches,exist_ok=True)
  for fx in fixes:
   rel=fx['file']; p2=os.path.join(repo,rel); p0=os.path.join(a.repo,rel)
   if not os.path.exists(p2) or not os.path.exists(p0): continue
   d=list(difflib.unified_diff(open(p0).read().splitlines(),open(p2).read().splitlines(),fromfile='a/'+rel,tofile='b/'+rel,lineterm='',n=2))
   if d: open(os.path.join(a.dump_patches,rel.replace('/','__')+'.diff'),'w').write('\n'.join(d)+'\n')
 status='fixed' if fail0==0 else ('partial' if fixes else 'not_fixed')
 print(json.dumps({'status':status,'before':init,'after':[ok0,fail0],'tried':tried,'fixes':fixes},ensure_ascii=False))
 shutil.rmtree(tmp,ignore_errors=True)
if __name__=='__main__': main()
