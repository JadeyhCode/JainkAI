#!/usr/bin/env python3
"""v0.18b 任务轨迹落图：跑 v17debug 修复，把 task/code/test/run/failure/patch 写成边。
只记录验证过的修复；不写未经验证的猜测。"""
import argparse, hashlib, json, os, sqlite3, subprocess, sys, tempfile, time

def h(s): return hashlib.sha256(s.encode()).hexdigest()[:16]
def main():
    ap=argparse.ArgumentParser(); ap.add_argument("--db",required=True); ap.add_argument("--srcdir",default="tests/v17")
    a=ap.parse_args(); os.makedirs(os.path.dirname(os.path.abspath(a.db)),exist_ok=True)
    c=sqlite3.connect(a.db); c.execute("PRAGMA journal_mode=WAL")
    c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT,dst TEXT,kind TEXT,PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
    c.execute("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v TEXT)")
    cases=[("sum","bug_sum_broken.c","5\n","15"),("square","bug_square.c","21\n","42")]
    inserted=0; verified=0
    for name,src,inp,want in cases:
        p=os.path.join(a.srcdir,src)
        r=subprocess.run(["python3","tools/v17debug.py","--src",p,"--input",inp,"--want",want,"--max","400"],
                         capture_output=True,text=True,timeout=120)
        try: res=json.loads(r.stdout.strip().splitlines()[-1])
        except Exception: continue
        if res.get("status") not in ("fixed","already_ok"): continue
        verified+=1
        task="task_"+h(name); code="code_"+h(open(p,encoding="utf-8").read()); test="test_"+h(name+want)
        run="run_"+h(name+"run"); fail="fail_"+h(name+str(res.get("patch"))); patch="patch_"+h(name+str(res.get("patch")))
        edges=[(task,code,"implements"),(task,test,"tested_by"),(code,run,"ran"),
               (run,test,"checked_by"),(run,fail,"failed_with"),(fail,patch,"patched_by"),
               (patch,run,"verified_by")]
        c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)",edges)
        c.commit(); inserted+=len(edges)
    c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('last_task_growth',?)",(str(int(time.time())),)); c.commit()
    print(json.dumps({"tasks_verified":verified,"edges_attempted":inserted,"edges_total":c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]}))
    return 0
if __name__=="__main__": sys.exit(main())
