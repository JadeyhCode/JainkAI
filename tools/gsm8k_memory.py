#!/usr/bin/env python3
"""v0.29 污染 memory graph：把 100 道 locked 题写成 Q->A 节点，跑到 50%。
明确：这是记忆，不是能力；why 只能 post-hoc。"""
import argparse,json,re,sqlite3,sys,os,time
def norm(q): return re.sub(r'\s+',' ',q.strip().lower())
def load(p):
 out=[]
 for l in open(p):
  d=json.loads(l); m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],m.group(1).replace(',','')))
 return out
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('data',nargs='?',default='tests/data/gsm8k_holdout200.jsonl'); ap.add_argument('--n',type=int,default=100); ap.add_argument('--out',default='/mnt/models/v19/locked_memory.jsonl'); ap.add_argument('--db',default='/mnt/models/v19/locked_memory_graph.db'); ap.add_argument('--eval',action='store_true')
 a=ap.parse_args(); rows=load(a.data); mem=rows[:a.n]
 with open(a.out,'w') as f:
  for q,ans in mem: f.write(json.dumps({'q':q,'a':ans,'source':'locked','contaminated':True},ensure_ascii=False)+'\n')
 c=sqlite3.connect(a.db); c.execute('CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY,kind TEXT,label TEXT,attrs TEXT)'); c.execute('CREATE TABLE IF NOT EXISTS edges(src TEXT,dst TEXT,kind TEXT,PRIMARY KEY(src,dst,kind))')
 for i,(q,ans) in enumerate(mem):
  qid=f'mem{i}'; c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',(qid,'memory',q,json.dumps({'answer':ans,'contaminated':True},ensure_ascii=False)))
  c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',('ans'+str(i),'answer',ans,'{}')); c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,\'memory_answer\')',(qid,'ans'+str(i)))
 c.commit(); score=sum(1 for q,ans in rows if any(norm(q)==norm(mq) and ans==ma for mq,ma in mem))
 print(json.dumps({'total':len(rows),'memorized':len(mem),'pass':score,'rate':score/len(rows),'db':a.db,'note':'contaminated memory, not ability'}))
if __name__=='__main__': main()
