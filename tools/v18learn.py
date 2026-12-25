#!/usr/bin/env python3
"""v0.18c 自学图增长（可验证闭包）：
种子 parent 链；用递归 CTE 推导 ancestor 边；每条边由路径构造，唯一约束去重。
不是 AGI 学习；是“关系闭包”级增长，用于规模/质量门。"""
import argparse, json, sqlite3, sys, time, os

def conn(path):
    c=sqlite3.connect(path, timeout=120)
    c.execute("PRAGMA journal_mode=WAL"); c.execute("PRAGMA synchronous=NORMAL")
    c.execute("PRAGMA temp_store=FILE"); c.execute("PRAGMA cache_size=-200000")
    c.execute("CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY, kind TEXT, label TEXT, attrs TEXT)")
    c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT, dst TEXT, kind TEXT, PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
    c.execute("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY, v TEXT)")
    return c

def seed(c, n):
    if c.execute("SELECT COUNT(*) FROM edges WHERE kind='parent'").fetchone()[0] >= n-1: return
    c.execute("BEGIN")
    c.execute("DELETE FROM edges WHERE kind IN ('parent','ancestor')")
    c.execute("DELETE FROM nodes WHERE id LIKE 'n%'")
    for i in range(n):
        c.execute("INSERT OR REPLACE INTO nodes(id,kind,label) VALUES(?,?,?)", (f"n{i}","node",str(i)))
        if i: c.execute("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,?)", (f"n{i-1}",f"n{i}","parent"))
    c.commit()

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--nodes",type=int,default=0)
    ap.add_argument("--target",type=int,default=250000000); ap.add_argument("--checkpoint-every",type=int,default=1000000)
    a=ap.parse_args()
    if a.nodes <= 0:
        import math
        a.nodes = int(math.sqrt(2 * a.target)) + 2
    c=conn(a.db); seed(c,a.nodes)
    cur=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
    need=max(0, a.target-cur)
    t=time.time(); c.execute("BEGIN")
    # 递归闭包：parent 路径 -> ancestor；只取剩余额度
    c.execute("""WITH RECURSIVE tc(x,y) AS (
        SELECT src,dst FROM edges WHERE kind='parent'
        UNION
        SELECT tc.x,e.dst FROM tc JOIN edges e ON tc.y=e.src WHERE e.kind='parent'
    ) INSERT OR IGNORE INTO edges(src,dst,kind)
      SELECT x,y,'ancestor' FROM tc LIMIT ?""", (need,))
    c.commit(); el=time.time()-t
    e=c.execute("SELECT COUNT(*) FROM edges").fetchone()[0]
    c.execute("INSERT OR REPLACE INTO meta(k,v) VALUES('checkpoint',?)",(str(e),)); c.commit()
    print(json.dumps({"edges":e,"seconds":round(el,2),"nodes":a.nodes,"target":a.target,"db_bytes":os.path.getsize(a.db)}))
    return 0
if __name__=="__main__": sys.exit(main())
