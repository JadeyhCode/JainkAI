#!/usr/bin/env python3
"""v0.19 流式硬跑：无源文件；worker 生成/验证，账本存 code/input/want。
证据 = v19rerun.py --db ... --id ...；仅验证通过入账。"""
import argparse, hashlib, json, multiprocessing as mp, os, random, sqlite3, subprocess, sys, tempfile, time

RULES=[("+","-"),("+","*"),("-","+"),("-","*"),("*","+"),("*","-")]
def h(s): return hashlib.sha256(s.encode()).hexdigest()

def run_one(i):
    rng=random.Random(1901+i); a=rng.randint(1,99); b=rng.randint(1,99); op=rng.choice(["+","-","*"])
    good=f'#include <stdio.h>\nint main(void){{printf("%d\\n",{a}{op}{b});return 0;}}\n'
    badop=rng.choice([c for c in "+-*" if c!=op]); bad=good.replace(f"{a}{op}{b}",f"{a}{badop}{b}",1)
    want=str(eval(f"{a}{op}{b}")); inp=f"{a} {b}"
    for frm,to in RULES:
        pos=bad.find(frm)
        if pos<0: continue
        cand=bad[:pos]+to+bad[pos+1:]
        with tempfile.TemporaryDirectory() as d:
            src=os.path.join(d,"x.c"); exe=os.path.join(d,"x"); open(src,"w").write(cand)
            cp=subprocess.run(["gcc","-std=c11","-O0","-o",exe,src],capture_output=True,text=True,timeout=20)
            if cp.returncode: continue
            try: p=subprocess.run([exe],input=inp+"\n",capture_output=True,text=True,timeout=2)
            except subprocess.TimeoutExpired: continue
            if p.returncode==0 and p.stdout.strip()==want:
                stmt=f"learned rule {frm}->{to} fixes task {i}: {inp} -> {want}"
                return (i,stmt,cand,inp,want)
    return None

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--n",type=int,default=250000000)
    ap.add_argument("--jobs",type=int,default=16); ap.add_argument("--start",type=int,default=0)
    ap.add_argument("--batch",type=int,default=10000); ap.add_argument("--report",type=int,default=100000)
    a=ap.parse_args(); os.makedirs(os.path.dirname(os.path.abspath(a.db)),exist_ok=True)
    c=sqlite3.connect(a.db); c.execute("PRAGMA journal_mode=WAL"); c.execute("PRAGMA synchronous=NORMAL")
    c.execute("""CREATE TABLE IF NOT EXISTS knowledge(
        id TEXT PRIMARY KEY, kind TEXT, statement TEXT, statement_hash TEXT, evidence TEXT, evidence_hash TEXT,
        source TEXT, created INTEGER, confidence REAL DEFAULT 1.0, tests_total INTEGER DEFAULT 0,
        tests_passed INTEGER DEFAULT 0, retention_checks INTEGER DEFAULT 0, retention_passed INTEGER DEFAULT 0,
        code TEXT, input TEXT, want TEXT)""")
    start=a.start if a.start else c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
    t=time.time(); ok=0; buf=[]
    with mp.Pool(a.jobs) as pool:
        for res in pool.imap_unordered(run_one, range(start,a.n), chunksize=64):
            if not res: continue
            i,stmt,code,inp,want=res
            kid="k"+h(stmt)[:16]+h(str(i))[:8]
            ev=f"python3 tools/v19rerun.py --db {a.db} --id {kid}"
            buf.append((kid,"skill",stmt,h(stmt),ev,h(ev),f"task{i}",int(time.time()),1,1,code,inp,want))
            ok+=1
            if len(buf)>=a.batch:
                c.executemany("""INSERT OR IGNORE INTO knowledge(id,kind,statement,statement_hash,evidence,evidence_hash,source,created,tests_total,tests_passed,code,input,want)
                                 VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)""",buf); c.commit(); buf=[]
                if ok % a.report == 0:
                    print(json.dumps({"new":ok,"total":c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0],"sec":round(time.time()-t,1)}),flush=True)
    if buf:
        c.executemany("""INSERT OR IGNORE INTO knowledge(id,kind,statement,statement_hash,evidence,evidence_hash,source,created,tests_total,tests_passed,code,input,want)
                         VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)""",buf); c.commit()
    total=c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
    print(json.dumps({"target":a.n,"start":start,"new":ok,"total":total,"seconds":round(time.time()-t,1),"rate":round(ok/max(.001,time.time()-t),2)}),flush=True)
    return 0
if __name__=="__main__": sys.exit(main())
