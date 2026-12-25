#!/usr/bin/env python3
"""v0.19 并行课程：算术任务 -> 单点 bug -> v17debug 修复 -> 证据重跑 -> 知识账本。
每个任务独立、可重跑；只计验证通过。"""
import argparse, hashlib, json, multiprocessing as mp, os, random, sqlite3, subprocess, sys, time

def h(s): return hashlib.sha256(s.encode()).hexdigest()
def apply_patch(src, p):
    i=p["pos"]
    return src[:i+1]+p["insert"]+src[i+1:] if "insert" in p else src[:i]+p["to"]+src[i+1:]

def make_tasks(n, outdir):
    os.makedirs(outdir,exist_ok=True); tasks=[]; rng=random.Random(1901)
    for k in range(n):
        a=rng.randint(1,99); b=rng.randint(1,99); op=rng.choice(["+","-","*"])
        good=f'#include <stdio.h>\nint main(void){{printf("%d\\n",{a}{op}{b});return 0;}}\n'
        badop=rng.choice([c for c in "+-*" if c!=op])
        bad=good.replace(f"{a}{op}{b}",f"{a}{badop}{b}",1)
        want=str(eval(f"{a}{op}{b}"))
        src=os.path.join(outdir,f"t{k}.c"); open(src,"w",encoding="utf-8").write(bad)
        tasks.append((k,src,f"{a} {b}",want))
    return tasks

def worker(t):
    k,src,inp,want=t
    r=subprocess.run(["python3","tools/v17debug.py","--src",src,"--input",inp+"\n","--want",want,"--max","400"],capture_output=True,text=True,timeout=180)
    try: d=json.loads(r.stdout.strip().splitlines()[-1])
    except Exception: return None
    if d.get("status") not in ("fixed","already_ok"): return None
    base=open(src,encoding="utf-8").read()
    fixed=apply_patch(base,d["patch"]) if d.get("status")=="fixed" else base
    fp=src[:-2]+".fixed.c"; open(fp,"w",encoding="utf-8").write(fixed)
    ev=f"python3 tools/v17lab.py --src {fp} --input '{inp}' --json"
    rr=subprocess.run(["sh","-c",ev],capture_output=True,text=True,timeout=30)
    if '"stdout": "'+want not in rr.stdout: return None
    return {"k":k,"statement":f"task {k}: patch {d.get('patch')} fixes {inp} -> {want}","evidence":ev,"source":src,"patch":d.get("patch")}

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--n",type=int,default=100); ap.add_argument("--jobs",type=int,default=8)
    ap.add_argument("--dir",default="/mnt/models/v19/curriculum")
    a=ap.parse_args(); os.makedirs(os.path.dirname(os.path.abspath(a.db)),exist_ok=True)
    c=sqlite3.connect(a.db); c.execute("PRAGMA journal_mode=WAL")
    c.execute("""CREATE TABLE IF NOT EXISTS knowledge(
        id TEXT PRIMARY KEY, kind TEXT, statement TEXT, statement_hash TEXT, evidence TEXT, evidence_hash TEXT,
        source TEXT, created INTEGER, confidence REAL DEFAULT 1.0, tests_total INTEGER DEFAULT 0,
        tests_passed INTEGER DEFAULT 0, retention_checks INTEGER DEFAULT 0, retention_passed INTEGER DEFAULT 0,
        UNIQUE(statement_hash,evidence_hash))""")
    t=time.time(); tasks=make_tasks(a.n,a.dir); ok=0; dup=0
    with mp.Pool(a.jobs) as pool:
        for res in pool.imap_unordered(worker, tasks, chunksize=4):
            if not res: continue
            sh=h(res["statement"]); eh=h(res["evidence"])
            try:
                c.execute("""INSERT INTO knowledge(id,kind,statement,statement_hash,evidence,evidence_hash,source,created,tests_total,tests_passed)
                             VALUES(?,?,?,?,?,?,?,?,1,1)""",
                          ("k"+sh[:16]+eh[:8],"skill",res["statement"],sh,res["evidence"],eh,res["source"],int(time.time())))
                ok+=1
            except sqlite3.IntegrityError: dup+=1
            if ok%100==0: c.commit()
    c.commit(); n=c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
    print(json.dumps({"tasks":a.n,"learned_new":ok,"duplicates":dup,"total":n,"seconds":round(time.time()-t,1),"rate_per_sec":round(ok/max(0.001,time.time()-t),2)}))
    return 0
if __name__=="__main__": sys.exit(main())
