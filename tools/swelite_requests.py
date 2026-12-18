#!/usr/bin/env python3
"""v0.16a SWE-lite 真实实例行为测试：对 requests 案例，
检出 base_commit，跑行为测试（base 应失败），再跑 SWE-lite runner（应修复）。
只读 issue + 行为测试；不是 SWE-bench 官方 resolved 分。"""
import argparse,json,os,shutil,subprocess,sys,tempfile
sys.path.insert(0,'tools')
import swelite_run as sr
CASES=[
 ('2317','091991be','test_2317.py'),
 ('863','a0df2cbb','test_863.py'),
 ('1963','110048f9','test_1963.py'),
 ('2148','fe693c49','test_2148.py'),
 ('2674','0be38a0c','test_2674.py'),
 ('3362','36453b95','test_3362.py'),
]
def run_case(repo,base,case_file,cases_dir,issue):
 tmp=tempfile.mkdtemp(prefix='swelite-req-')
 try:
  work=os.path.join(tmp,'repo')
  subprocess.run(['git','clone','-q','--no-hardlinks',repo,work],check=True)
  subprocess.run(['git','checkout','-q',base],cwd=work,check=True)
  tests=os.path.join(tmp,'tests'); os.makedirs(tests)
  shutil.copy(os.path.join(cases_dir,case_file),tests)
  ok0,fail0,_=sr.run_tests(work,tests)
  dump=os.path.join(os.getcwd(),'_bench','swelite_patches',case_file[len('test_'):-3])
  r=subprocess.run([sys.executable,'tools/swelite_run.py','--repo',work,'--tests',tests,'--issue',issue,'--dump-patches',dump],
                   capture_output=True,text=True)
  try: out=json.loads(r.stdout.strip().splitlines()[-1])
  except Exception: out={'raw':r.stdout[-400:],'err':r.stderr[-400:]}
  return {'case':case_file,'base':base,'base_result':[ok0,fail0],'runner':out}
 finally:
  shutil.rmtree(tmp,ignore_errors=True)
def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--repo',default='/tmp/requests_test')
 ap.add_argument('--cases',default='tests/fixtures/swelite/requests_cases')
 ap.add_argument('--issue',default='')
 a=ap.parse_args()
 issues={}
 for l in open('_bench/data/swebench_lite.jsonl'):
  r=json.loads(l); issues[r['instance_id']]=r['problem_statement']
 for name,base,cf in CASES:
  issue=issues.get('psf__requests-'+name,'')
  ipath=os.path.join(tempfile.gettempdir(),'issue_'+name+'.txt')
  open(ipath,'w').write(issue)
  print(json.dumps(run_case(a.repo,base,cf,a.cases,ipath),ensure_ascii=False))
if __name__=='__main__': main()
