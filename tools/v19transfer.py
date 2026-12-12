#!/usr/bin/env python3
"""v0.19 迁移：从 10k 账本抽 operator->operator 规则，应用到新任务，仅验证通过入账。"""
import argparse, hashlib, json, multiprocessing as mp, os, random, re, resource, sqlite3, subprocess, sys, time

def h(s): return hashlib.sha256(s.encode()).hexdigest()

def load_rules(db):
    rules=set()
    if not db or not os.path.exists(db): return sorted({("+","-"),("+","*"),("-","+"),("-","*"),("*","+"),("*","-")})
    c=sqlite3.connect(db)
    for (s,) in c.execute("SELECT statement FROM knowledge"):
        m=re.search(r"patch (\{.*?\})",s)
        if not m: continue
        try: d=eval(m.group(1))
        except Exception: continue
        if "insert" not in d and d.get("from") and d.get("to"): rules.add((d["from"],d["to"]))
    return sorted(rules)

def make(n,outdir,start=0):
    os.makedirs(outdir,exist_ok=True); rng=random.Random(2909); out=[]
    for k in range(n):
        a=rng.randint(1,99); b=rng.randint(1,99); op=rng.choice(["+","-","*"])
        good=f'#include <stdio.h>\nint main(void){{printf("%d\\n",{a}{op}{b});return 0;}}\n'
        badop=rng.choice([c for c in "+-*" if c!=op])
        bad=good.replace(f"{a}{op}{b}",f"{a}{badop}{b}",1)
        src=os.path.join(outdir,f"u{k}.c")
        if k >= start:
            open(src,"w",encoding="utf-8").write(bad)
            out.append((k,src,f"{a} {b}",str(eval(f"{a}{op}{b}"))))
    return out

def try_task(args):
    k,src,inp,want,rules=args
    base=open(src,encoding="utf-8").read()
    for bad,good in rules:
        for i,ch in enumerate(base):
            if ch!=bad: continue
            cand=base[:i]+good+base[i+1:]
            p=os.path.join(os.path.dirname(src),f"u{k}.c"); open(p,"w",encoding="utf-8").write(cand)
            exe=p[:-2]+".bin"
            cp=subprocess.run(["gcc","-std=c11","-O0","-o",exe,p],capture_output=True,text=True,timeout=20)
            if cp.returncode: continue
            try: r=subprocess.run([exe],input=inp+"\n",capture_output=True,text=True,timeout=2)
            except subprocess.TimeoutExpired: continue
            if r.returncode==0 and r.stdout.strip()==want:
                fixed=p[:-2]+".fixed.c"; open(fixed,"w",encoding="utf-8").write(cand)
                return {"k":k,"statement":f"learned rule {bad}->{good} fixes task {k}: {inp} -> {want}",
                        "evidence":f"python3 tools/v17lab.py --src {fixed} --input '{inp}' --json","source":src}
    return None

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--n",type=int,default=100); ap.add_argument("--jobs",type=int,default=8)
    ap.add_argument("--dir",default="/mnt/models/v19/transfer"); ap.add_argument("--learn-db",default="/mnt/models/v19/k10k.db")
    ap.add_argument("--start",type=int,default=0)
    a=ap.parse_args(); rules=load_rules(a.learn_db); t=time.time()
    c=sqlite3.connect(a.db); c.execute("PRAGMA journal_mode=WAL")
    c.execute("""CREATE TABLE IF NOT EXISTS knowledge(
        id TEXT PRIMARY KEY, kind TEXT, statement TEXT, statement_hash TEXT, evidence TEXT, evidence_hash TEXT,
        source TEXT, created INTEGER, confidence REAL DEFAULT 1.0, tests_total INTEGER DEFAULT 0,
        tests_passed INTEGER DEFAULT 0, retention_checks INTEGER DEFAULT 0, retention_passed INTEGER DEFAULT 0,
        UNIQUE(statement_hash,evidence_hash))""")
    tasks=make(a.n,a.dir,a.start); ok=0; dup=0
    with mp.Pool(a.jobs) as pool:
        for res in pool.imap_unordered(try_task,[(k,s,i,w,rules) for k,s,i,w in tasks],chunksize=4):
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
    print(json.dumps({"tasks":a.n,"start":a.start,"rules":len(rules),"learned_new":ok,"duplicates":dup,"total":n,"seconds":round(time.time()-t,1),"rate_per_sec":round(ok/max(.001,time.time()-t),2)}))
    return 0
if __name__=="__main__": sys.exit(main())
