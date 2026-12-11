#!/usr/bin/env python3
"""v0.18a 落盘图：SQLite/WAL，node/edge 唯一约束，批量写/审计/checkpoint。
边是唯一事实；node 表只存可选元数据，不强制外键（大规模边优先）。"""
import argparse, json, os, sqlite3, sys, time

def conn(path):
    c = sqlite3.connect(path, timeout=60)
    c.execute("PRAGMA journal_mode=WAL")
    c.execute("PRAGMA synchronous=NORMAL")
    c.execute("PRAGMA temp_store=MEMORY")
    c.execute("CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY, kind TEXT, label TEXT, attrs TEXT)")
    c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT, dst TEXT, kind TEXT, PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
    c.execute("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY, v TEXT)")
    return c

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("db")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("init"); p.add_argument("--force", action="store_true")
    p = sub.add_parser("add-node"); p.add_argument("id"); p.add_argument("kind"); p.add_argument("label", nargs="?", default="")
    p = sub.add_parser("add-edge"); p.add_argument("src"); p.add_argument("dst"); p.add_argument("kind")
    p = sub.add_parser("bulk"); p.add_argument("file"); p.add_argument("--batch", type=int, default=100000)
    p = sub.add_parser("stats")
    p = sub.add_parser("audit")
    p = sub.add_parser("checkpoint"); p.add_argument("label")
    p = sub.add_parser("sample"); p.add_argument("n", type=int, default=5)
    a = ap.parse_args()
    if a.cmd == "init" and a.force and os.path.exists(a.db): os.remove(a.db)
    c = conn(a.db)
    if a.cmd == "init":
        c.commit(); print(json.dumps({"db": a.db, "status": "ok"})); return 0
    if a.cmd == "add-node":
        c.execute("INSERT OR REPLACE INTO nodes(id,kind,label) VALUES(?,?,?)", (a.id,a.kind,a.label)); c.commit()
        print(json.dumps({"node": a.id})); return 0
    if a.cmd == "add-edge":
        before=c.total_changes
        c.execute("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", (a.src,a.dst,a.kind)); c.commit()
        print(json.dumps({"edge": [a.src,a.dst,a.kind], "inserted": c.total_changes > before})); return 0
    if a.cmd == "bulk":
        n=0; t=time.time()
        with open(a.file, encoding="utf-8") as f:
            batch=[]; ins=c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)")
            for line in f:
                p=line.rstrip("\n").split("\t")
                if len(p)!=3: continue
                batch.append(tuple(p)); n+=1
                if len(batch)>=a.batch:
                    c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", batch); c.commit(); batch=[]
            if batch: c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", batch); c.commit()
        el=time.time()-t; print(json.dumps({"lines":n,"seconds":round(el,2),"edges_per_sec":round(n/el,1) if el else 0})); return 0
    if a.cmd == "stats":
        e=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]; n=c.execute("SELECT COUNT(*) FROM nodes").fetchone()[0]
        k=c.execute("SELECT COUNT(DISTINCT kind) FROM edges").fetchone()[0]; sz=os.path.getsize(a.db) if os.path.exists(a.db) else 0
        print(json.dumps({"nodes":n,"edges":e,"kinds":k,"db_bytes":sz})); return 0
    if a.cmd == "audit":
        e=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
        dup=c.execute("SELECT COUNT(*) FROM (SELECT src,dst,kind,COUNT(*) c FROM edges GROUP BY src,dst,kind HAVING c>1)").fetchone()[0]
        print(json.dumps({"edges":e,"duplicates":dup,"audit":"pass" if dup==0 else "fail"})); return 0
    if a.cmd == "checkpoint":
        c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('checkpoint',?)", (a.label,)); c.commit()
        e=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
        print(json.dumps({"checkpoint":a.label,"edges":e})); return 0
    if a.cmd == "sample":
        rows=c.execute("SELECT src,dst,kind FROM edges LIMIT ?", (a.n,)).fetchall()
        print(json.dumps({"sample":rows})); return 0
    return 2
if __name__ == "__main__":
    sys.exit(main())
