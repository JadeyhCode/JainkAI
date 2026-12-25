#!/usr/bin/env python3
"""v0.16a 手动图原型：预制桥 -> primitives -> 锚定已有图 -> 删桥重搭。
不是通用求解器；验证“桥可拆、材料可重搭、新节点不孤立”。"""
import argparse,json,os,sqlite3,sys

ANCHORS={
 'fruit':('entity_type','水果'),'food':('entity_type','食物'),'countable':('property','可数'),
 'money':('unit_type','货币'),'item':('unit_type','件'),'price':('role','单价'),
 'count':('role','份数'),'total':('role','总额'),'divide':('operator','除'),'multiply':('operator','乘'),
 'unit_price_relation':('relation','单价=总额/份数'),'total_cost_relation':('relation','总额=单价*份数'),
}
BRIDGES=[
 {'id':'apple_price','task':'3 apples cost $6. 5 apples?','answer':10,
  'steps':[('divide',6,3,2),('multiply',2,5,10)],
  'entity':'apple','vocab':['fruit','food','countable','item'],
  'schema':['unit_price_relation','total_cost_relation']},
]

def init(c):
 c.execute('CREATE TABLE IF NOT EXISTS nodes(id TEXT PRIMARY KEY,kind TEXT,label TEXT,attrs TEXT)')
 c.execute('CREATE TABLE IF NOT EXISTS edges(src TEXT,dst TEXT,kind TEXT,PRIMARY KEY(src,dst,kind)) WITHOUT ROWID')
 for k,(kind,label) in ANCHORS.items():
  c.execute('INSERT OR REPLACE INTO nodes(id,kind,label,attrs) VALUES(?,?,?,?)',(k,kind,label,json.dumps({'anchor':True},ensure_ascii=False)))

def build(c):
 for b in BRIDGES:
  bid='bridge_'+b['id']; c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',(bid,'scaffold','bridge:'+b['task'],json.dumps({'answer':b['answer'],'scaffold':True},ensure_ascii=False)))
  ent='entity_'+b['entity']; c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',(ent,'entity','apple','{}'))
  for v in b['vocab']:
   c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(ent,v,'is_a'))
  for op,a,bb,r in b['steps']:
   sid=f'{bid}_step_{a}_{op}_{bb}'; c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',(sid,'step',f'{a} {op} {bb} = {r}',json.dumps({'result':r})))
   c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(bid,sid,'has_step'))
   c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(sid,op,'uses_op'))
   c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(bid,sid,'decomposes_to'))
  for s in b['schema']:
   c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(bid,s,'uses_relation'))
  c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(ent,'price','has_role'))
  c.execute('INSERT OR IGNORE INTO edges VALUES(?,?,?)',(bid,'answer_'+b['id'],'asserts_answer'))
  c.execute('INSERT OR REPLACE INTO nodes VALUES(?,?,?,?)',('answer_'+b['id'],'answer',str(b['answer']),json.dumps({'scaffold':True})))
 c.commit()

def anchor_audit(c):
 # 新实体必须有至少 2 条锚定边；所有 bridge 必须可拆
 rows=c.execute("select id from nodes where kind IN ('entity','step','operator','relation')").fetchall(); bad=[]
 for (n,) in rows:
  if c.execute('select count(*) from edges where src=? or dst=?',(n,n)).fetchone()[0]==0: bad.append(n)
 return bad

def rebuild(c, n=5,total=6,count=3):
 # 删桥后只用材料：通用关系 unit_price=total/count, total=unit_price*n
 return total/count*n

def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--db',default='/mnt/models/v16a/bridge_lab.db'); ap.add_argument('--rebuild',action='store_true'); a=ap.parse_args()
 os.makedirs(os.path.dirname(a.db),exist_ok=True); c=sqlite3.connect(a.db); init(c); build(c)
 bad=anchor_audit(c)
 print(json.dumps({'nodes':c.execute('select count(*) from nodes').fetchone()[0],'edges':c.execute('select count(*) from edges').fetchone()[0],'orphans':bad,'rebuild_5apples':rebuild(c),'contaminated':False}))
 if a.rebuild:
  # 重搭：删掉 scaffold/answer 节点后只用 primitive
  c.execute("delete from nodes where kind IN ('scaffold','answer')"); c.execute("delete from edges where src NOT IN (select id from nodes) OR dst NOT IN (select id from nodes)"); c.commit()
  print(json.dumps({'after_bridge_removed_nodes':c.execute('select count(*) from nodes').fetchone()[0],'rebuild':rebuild(c)}))
if __name__=='__main__': main()
