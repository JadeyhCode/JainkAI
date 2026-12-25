#!/usr/bin/env python3
"""把蒸馏出的正确步骤写成 procedure 图（SQLite）。"""
import argparse,json,os,sqlite3,sys,time
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('steps'); ap.add_argument('--db',default='/mnt/models/v19/procedure_graph.db'); a=ap.parse_args()
 c=sqlite3.connect(a.db); c.execute("CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY,kind TEXT,label TEXT,attrs TEXT)")
 c.execute("CREATE TABLE IF NOT EXISTS edges(src TEXT,dst TEXT,kind TEXT,PRIMARY KEY(src,dst,kind)) WITHOUT ROWID")
 n=0
 for l in open(a.steps):
  d=json.loads(l); qid='q%06d'%n; n+=1
  c.execute("INSERT OR REPLACE INTO nodes(id,kind,label,attrs) VALUES(?,?,?,?)",(qid,'task',d['q'],json.dumps({'gold':d['gold']},ensure_ascii=False)))
  prev=None
  for i,st in enumerate(d['steps']):
   sid=f'{qid}_s{i}'
   c.execute("INSERT OR REPLACE INTO nodes(id,kind,label,attrs) VALUES(?,?,?,?)",(sid,'step',st['expr'],json.dumps({'result':st['result']},ensure_ascii=False)))
   c.execute("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,'has_step')",(qid,sid))
   if prev: c.execute("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,'next')",(prev,sid))
   op='?'
   for o in '+-*/':
    if o in st['expr']: op=o; break
   c.execute("INSERT OR IGNORE INTO nodes(id,kind,label,attrs) VALUES(?,?,?,?)",(op,'operator',op,'{}'))
   c.execute("INSERT OR IGNORE INTO edges(src,dst,kind) VALUES(?,?,'uses_op')",(sid,op))
   prev=sid
 c.commit(); print(json.dumps({'tasks':n,'nodes':c.execute('select count(*) from nodes').fetchone()[0],'edges':c.execute('select count(*) from edges').fetchone()[0],'db':a.db}))
if __name__=='__main__': sys.exit(main())
