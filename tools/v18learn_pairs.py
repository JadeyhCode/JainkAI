#!/usr/bin/env python3
"""v0.18d 可恢复闭包增长：链式 parent，按距离分批生成 ancestor 边。
每条 edge 由 n_i -> n_j 路径构造；唯一约束；每 1M/10M checkpoint。
状态存 meta：dist,i,edges。"""
import argparse, json, os, sqlite3, sys, time

def conn(path, tmp):
    os.environ["SQLITE_TMPDIR"] = tmp
    c=sqlite3.connect(path, timeout=120)
    c.execute("PRAGMA journal_mode=WAL"); c.execute("PRAGMA synchronous=NORMAL")
    c.execute("PRAGMA temp_store=FILE"); c.execute("PRAGMA cache_size=-200000")
    c.execute("CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY, kind TEXT, label TEXT, attrs TEXT)")
    c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT, dst TEXT, kind TEXT, PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
    c.execute("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY, v TEXT)")
    return c

def meta(c,k,d=None):
    r=c.execute("SELECT v FROM meta WHERE k=?",(k,)).fetchone()
    if d is not None:
        c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES(?,?)",(k,str(d))); c.commit(); return str(d)
    return r[0] if r else None

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--target",type=int,default=250000000)
    ap.add_argument("--nodes",type=int,default=22365); ap.add_argument("--batch",type=int,default=100000)
    ap.add_argument("--checkpoint-every",type=int,default=1000000)
    a=ap.parse_args(); d=os.path.dirname(os.path.abspath(a.db)); os.makedirs(d,exist_ok=True)
    tmp=os.path.join(d,"tmp"); os.makedirs(tmp,exist_ok=True); c=conn(a.db,tmp)
    if c.execute("SELECT COUNT(*) FROM nodes").fetchone()[0]==0:
        c.execute("BEGIN")
        c.executemany("INSERT OR REPLACE INTO nodes(id,kind,label) VALUES(?,?,?)",
                      [(f"n{i}","node",str(i)) for i in range(a.nodes)])
        c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)",
                      [(f"n{i}",f"n{i+1}","parent") for i in range(a.nodes-1)])
        c.commit(); meta(c,"dist",2); meta(c,"i",0)
    cur=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
    dist=int(meta(c,"dist","2")); i=int(meta(c,"i","0")); t=time.time(); last=cur
    rows=[]; limit_total=0
    while cur + len(rows) < a.target:
        n=a.nodes
        if dist >= n:
            break
        while len(rows) < a.batch and i < n-dist and cur + len(rows) < a.target:
            rows.append((f"n{i}",f"n{i+dist}","ancestor")); i+=1
        if i >= n-dist:
            dist += 1; i = 0
        if len(rows) >= a.batch:
            c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", rows); c.commit()
            cur=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
            rows=[]
            meta(c,"dist",dist); meta(c,"i",i)
            if cur-last >= a.checkpoint_every:
                last=cur
                c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('checkpoint',?)",(str(cur),)); c.commit()
                print(json.dumps({"edges":cur,"target":a.target,"dist":dist,"seconds":round(time.time()-t,1)}), flush=True)
    if rows:
        c.executemany("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", rows); c.commit()
        cur=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
    meta(c,"dist",dist); meta(c,"i",i)
    c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('checkpoint',?)",(str(cur),)); c.commit()
    print(json.dumps({"edges":cur,"target":a.target,"dist":dist,"i":i,"seconds":round(time.time()-t,1),"db_bytes":os.path.getsize(a.db)}))
    return 0
if __name__=="__main__": sys.exit(main())
