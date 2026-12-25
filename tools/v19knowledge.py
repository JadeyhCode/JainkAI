#!/usr/bin/env python3
"""v0.19 知识账本：只有通过证据命令且去重的独立知识/技能项才计数。
闭包边不算。"""
import argparse, hashlib, json, os, sqlite3, subprocess, sys, time

def h(s): return hashlib.sha256(s.encode()).hexdigest()

def conn(path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    c=sqlite3.connect(path, timeout=60)
    c.execute("PRAGMA journal_mode=WAL")
    c.execute("""CREATE TABLE IF NOT EXISTS knowledge(
        id TEXT PRIMARY KEY, kind TEXT NOT NULL, statement TEXT NOT NULL,
        statement_hash TEXT NOT NULL, evidence TEXT NOT NULL, evidence_hash TEXT NOT NULL,
        source TEXT, created INTEGER, confidence REAL DEFAULT 1.0,
        tests_total INTEGER DEFAULT 0, tests_passed INTEGER DEFAULT 0,
        retention_checks INTEGER DEFAULT 0, retention_passed INTEGER DEFAULT 0,
        UNIQUE(statement_hash, evidence_hash))""")
    c.execute("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v TEXT)")
    return c

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db")
    sub=ap.add_subparsers(dest="cmd",required=True)
    p=sub.add_parser("add"); p.add_argument("--kind",required=True); p.add_argument("--statement",required=True)
    p.add_argument("--evidence",required=True); p.add_argument("--expect",default=""); p.add_argument("--source",default="")
    p.add_argument("--timeout",type=float,default=30)
    p=sub.add_parser("stats"); p=sub.add_parser("audit")
    p=sub.add_parser("checkpoint"); p.add_argument("label")
    p=sub.add_parser("list"); p.add_argument("--limit",type=int,default=5)
    p=sub.add_parser("retention"); p.add_argument("--sample",type=int,default=5); p.add_argument("--timeout",type=float,default=30)
    a=ap.parse_args(); c=conn(a.db)
    if a.cmd=="add":
        try:
            r=subprocess.run(["sh","-c",a.evidence],capture_output=True,text=True,timeout=a.timeout)
        except subprocess.TimeoutExpired:
            print(json.dumps({"status":"timeout"})); return 2
        out=(r.stdout or "")+(r.stderr or "")
        ok=(r.returncode==0 and a.expect in out) if a.expect else (r.returncode==0)
        if not ok:
            print(json.dumps({"status":"rejected","rc":r.returncode,"expect":a.expect,"evidence":a.evidence})); return 1
        sh=h(a.statement); eh=h(a.evidence)
        try:
            c.execute("""INSERT INTO knowledge(id,kind,statement,statement_hash,evidence,evidence_hash,source,created,tests_total,tests_passed)
                         VALUES(?,?,?,?,?,?,?,?,1,1)""",
                      ("k"+sh[:16]+eh[:8],a.kind,a.statement,sh,a.evidence,eh,a.source,int(time.time())))
            c.commit(); print(json.dumps({"status":"learned","id":"k"+sh[:16]+eh[:8]})); return 0
        except sqlite3.IntegrityError:
            print(json.dumps({"status":"duplicate"})); return 0
    if a.cmd=="stats":
        n=c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
        k=c.execute("SELECT COUNT(DISTINCT kind) FROM knowledge").fetchone()[0]
        ret=c.execute("SELECT COALESCE(SUM(retention_checks),0),COALESCE(SUM(retention_passed),0) FROM knowledge").fetchone()
        print(json.dumps({"knowledge":n,"kinds":k,"retention_checks":ret[0],"retention_passed":ret[1]})); return 0
    if a.cmd=="audit":
        n=c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
        bad=c.execute("SELECT COUNT(*) FROM knowledge WHERE tests_total<=0 OR tests_passed<=0 OR evidence=''").fetchone()[0]
        print(json.dumps({"knowledge":n,"missing_evidence":bad,"audit":"pass" if bad==0 and n>0 else "fail"})); return 0
    if a.cmd=="checkpoint":
        n=c.execute("SELECT COUNT(*) FROM knowledge").fetchone()[0]
        c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('checkpoint',?)",(a.label+"="+str(n),)); c.commit()
        print(json.dumps({"checkpoint":a.label,"knowledge":n})); return 0
    if a.cmd=="list":
        rows=c.execute("SELECT id,kind,statement,source FROM knowledge ORDER BY created DESC LIMIT ?",(a.limit,)).fetchall()
        print(json.dumps(rows,ensure_ascii=False)); return 0
    if a.cmd=="retention":
        rows=c.execute("SELECT id,evidence FROM knowledge ORDER BY random() LIMIT ?",(a.sample,)).fetchall()
        ok=0
        for kid,ev in rows:
            try:
                r=subprocess.run(["sh","-c",ev],capture_output=True,text=True,timeout=a.timeout)
                good=r.returncode==0
            except subprocess.TimeoutExpired: good=False
            c.execute("UPDATE knowledge SET retention_checks=retention_checks+1,retention_passed=retention_passed+? WHERE id=?",(1 if good else 0,kid))
            ok+=1 if good else 0
        c.commit(); print(json.dumps({"checked":len(rows),"passed":ok})); return 0
    return 2
if __name__=="__main__": sys.exit(main())
