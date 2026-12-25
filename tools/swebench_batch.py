#!/usr/bin/env python3
"""v0.16a SWE-bench Lite 批量探针：对实例检出 base，用 SWE-lite 候选模板生成补丁，
检查是否能生成与真实修复等价的文本（仅事后对照，不用于生成）。"""
import json,os,re,subprocess,sys
sys.path.insert(0,'tools')
import swelite_run as sr
def load(path):
 import pyarrow.parquet as pq
 t=pq.read_table(path,columns=['instance_id','repo','base_commit','problem_statement','patch'])
 return t.to_pylist()
def changed_lines(patch):
 out=[]
 for l in patch.splitlines():
  if l.startswith('+') and not l.startswith('+++'): out.append(l[1:].strip())
  if l.startswith('-') and not l.startswith('---'): out.append(l[1:].strip())
 return [x for x in out if x]
def main():
 repo_dir=sys.argv[2] if len(sys.argv)>2 else '/tmp/requests_test'
 rows=[r for r in load(sys.argv[1]) if r['repo']=='psf/requests']
 for r in rows:
  try: subprocess.run(['git','checkout','-q',r['base_commit']],cwd=repo_dir,check=True)
  except Exception as e: print(r['instance_id'],'checkout fail'); continue
  files=re.findall(r'diff --git a/(\S+) b/',r['patch'])
  real=changed_lines(r['patch'])
  hit=False; matched=None
  for f in files:
   p=os.path.join(repo_dir,f)
   if not os.path.exists(p): continue
   text=open(p).read()
   # 对每个函数生成候选，检查是否有候选包含真实改动行
   for m in re.finditer(r'^[ \t]*def (\w+)\(',text,re.M):
    fn=m.group(1); rng=sr.func_range(text,fn)
    if not rng: continue
    ft=text[rng[0]:rng[1]]
    for cand in sr.candidate_patches(ft,'AssertionError'):
     for line in real:
      if line and line in cand:
       hit=True; matched=(fn,line[:60]); break
     if hit: break
    if hit: break
   if hit: break
  print(json.dumps({'instance':r['instance_id'],'files':files,'patch_lines':len(real),'candidate_covers_real_line':hit,'matched':matched},ensure_ascii=False))
if __name__=='__main__': main()
