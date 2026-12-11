#!/usr/bin/env python3
"""v0.18c 任务驱动循环：变异 -> v17debug 修复 -> 只写验证过的轨迹边。"""
import argparse, hashlib, json, os, sqlite3, subprocess, sys, tempfile
def h(s): return hashlib.sha256(s.encode()).hexdigest()[:16]
def main():
    ap=argparse.ArgumentParser(); ap.add_argument("--db",required=True); ap.add_argument("--seed",default="tests/v17/bug_sum.c")
    ap.add_argument("--max",type=int,default=10); ap.add_argument("--outdir",default="/tmp/v18mut")
    a=ap.parse_args(); os.makedirs(a.outdir,exist_ok=True)
    subprocess.run(["python3","tools/v17mutate.py","--src",a.seed,"--outdir",a.outdir,"--max",str(a.max)],check=True,capture_output=True)
    c=sqlite3.connect(a.db); c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT,dst TEXT,kind TEXT,PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
    verified=0; added=0
    for f in sorted(os.listdir(a.outdir))[:a.max]:
        p=os.path.join(a.outdir,f)
        r=subprocess.run(["python3","tools/v17debug.py","--src",p,"--input","5\n","--want","15","--max","400"],
                         capture_output=True,text=True,timeout=120)
        try: res=json.loads(r.stdout.strip().splitlines()[-1])
        except Exception: continue
        if res.get("status") not in ("fixed","already_ok"): continue
        verified+=1
        task="task_"+h(f); code="code_"+h(open(p,encoding='utf-8').read()); test="test_"+"sum5_15"
        run="run_"+h(f+"run"); fail="fail_"+h(f+str(res.get("patch"))); patch="patch_"+h(f+str(res.get("patch")))
        es=[(task,code,"implements"),(task,test,"tested_by"),(code,run,"ran"),(run,test,"checked_by"),
            (run,fail,"failed_with"),(fail,patch,"patched_by"),(patch,run,"verified_by")]
        c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)",es); c.commit(); added+=len(es)
    c.close(); print(json.dumps({"mutations":a.max,"verified":verified,"edges_attempted":added}))
    return 0
if __name__=="__main__": sys.exit(main())
