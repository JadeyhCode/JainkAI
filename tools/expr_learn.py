#!/usr/bin/env python3
"""v0.16a 持续学习原型：把 dev 上正确表达式抽成 (算子序列, 数字数, 关键词) 规则入图；
新题先查规则再 DP 枚举。locked 只验收。"""
import argparse,json,re,sys,sqlite3,time,collections
sys.path.insert(0,'tools')
import expr_dp as dp
def ops_of(e): return ''.join(c for c in e if c in '+-*/')
def keywords(q):
 return [k for k in ['total','left','remain','each','per','more than','times','half','twice','percent','discount','cost','price','sold','gave','spent','bought','share','altogether','together'] if k in q.lower()]
def learn(path,db,max_n=4,limit=None):
 c=sqlite3.connect(db)
 c.execute('CREATE TABLE IF NOT EXISTS rules(id INTEGER PRIMARY KEY AUTOINCREMENT, ops TEXT, nnums INTEGER, keyword TEXT, expr TEXT, hits INTEGER DEFAULT 0, source TEXT)')
 c.execute('CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v TEXT)')
 n=0;ok=0
 for i,l in enumerate(open(path)):
  if limit and i>=limit: break
  try: d=json.loads(l)
  except Exception: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if not m: continue
  g=float(m.group(1).replace(',',''))
  ns=dp.numbers(d['question']); allv=dp.enum(ns,max_n)
  hit=[(v,e) for v,e in allv.items() if abs(v-g)<1e-6]
  if not hit: continue
  ok+=1; v,e=hit[0]; n+=1
  for kw in (keywords(d['question']) or ['_']):
   c.execute('INSERT INTO rules(ops,nnums,keyword,expr,source) VALUES(?,?,?,?,?)',(ops_of(e),len(ns),kw,e,'dev'))
 c.commit(); return n,ok,c
def apply(q,rules):
 ns=dp.numbers(q); cands=[]
 for r in rules:
  if r[1]!=len(ns): continue
  # 仅作为提示：按算子序列在 DP 候选里找同算子序列表达式
  for v,e in dp.enum(ns,min(4,len(ns))).items():
   if ops_of(e)==r[0]: cands.append((v,e))
 return cands
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('--dev',default='tests/data/gsm8k_dev200.jsonl'); ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl'); ap.add_argument('--db',default='/mnt/models/v16a/expr_rules.db'); ap.add_argument('--limit',type=int,default=None); a=ap.parse_args()
 n,ok,c=learn(a.dev,a.db,limit=a.limit)
 rules=c.execute('SELECT ops,nnums,keyword,expr FROM rules').fetchall()
 print('learned rules',len(rules),'from dev correct',ok,'/',n)
 # 统计：规则在 locked 上命中率（仅算子序列匹配，不含答案）
 hit=0; tot=0; match=0
 for l in open(a.test):
  d=json.loads(l); g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  ns=dp.numbers(d['question']); allv=dp.enum(ns,4)
  if not allv: continue
  tot+=1
  cs=apply(d['question'],rules)
  if cs:
   match+=1
   if any(abs(v-g)<1e-6 for v,e in cs): hit+=1
 print(json.dumps({'test':tot,'rule_matched':match,'rule_hit':hit}))
if __name__=='__main__': main()
