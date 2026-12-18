#!/usr/bin/env python3
"""v0.16a SWE-bench Lite 探针：对给定实例，检出 base，定位真实补丁文件/函数，
检查 SWE-lite 候选模板是否覆盖真实修复（只读三列+patch 仅作事后对照）。"""
import json,os,re,subprocess,sys
sys.path.insert(0,'tools')
import swelite_run as sr
def load(path):
 import pyarrow.parquet as pq
 t=pq.read_table(path,columns=['instance_id','repo','base_commit','problem_statement','patch'])
 return t.to_pylist()
def run(repo_dir, instance, base, patch):
 subprocess.run(['git','checkout','-q',base],cwd=repo_dir,check=True)
 files=re.findall(r'diff --git a/(\S+) b/',patch)
 changed=re.findall(r'^[-+](?![-+]).*$',patch,re.M)
 return files,changed
if __name__=='__main__':
 rows=load(sys.argv[1])
 for r in rows:
  print(r['instance_id'],r['base_commit'][:8],re.findall(r'diff --git a/(\S+) b/',r['patch'])[:3])
