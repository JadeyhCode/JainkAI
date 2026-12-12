#!/usr/bin/env python3
"""v0.20 决策树 selector：dev 上学选 g/r/c；locked 只评测。
特征只用题干结构 + 三执行器输出/一致性，不用 gold。"""
import argparse,json,math,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
def feats(q,vals):
 s=q.lower(); ns=re.findall(r'\d[\d,]*(?:\.\d+)?',q)
 def intv(v): return v is not None and abs(float(v)-round(float(v)))<1e-9
 return {
  'nnum': min(4,len(ns)), 'len': min(4,len(q)//50),
  'howmany':'how many' in s, 'howmuch':'how much' in s,
  'total':'total' in s or 'together' in s, 'left':'left' in s or 'remain' in s,
  'each':'each' in s, 'per':' per ' in s, 'more':'more than' in s,
  'times':'times' in s, 'half':'half' in s, 'pct':'%' in s or 'percent' in s,
  'g':vals['g'] is not None,'r':vals['r'] is not None,'c':vals['c'] is not None,
  'gr':vals['g'] is not None and vals['r'] is not None and abs(float(vals['g'])-float(vals['r']))<1e-9,
  'gc':vals['g'] is not None and vals['c'] is not None and abs(float(vals['g'])-float(vals['c']))<1e-9,
  'rc':vals['r'] is not None and vals['c'] is not None and abs(float(vals['r'])-float(vals['c']))<1e-9,
  'gint':intv(vals['g']),'rint':intv(vals['r']),'cint':intv(vals['c']),
 }
def ent(rows):
 n=len(rows); cnt={}
 for _,y in rows: cnt[y]=cnt.get(y,0)+1
 return -sum((v/n)*math.log2(v/n) for v in cnt.values()) if n else 0
def build(rows,depth=0,maxd=4):
 if depth>=maxd or len(rows)<8 or len({y for _,y in rows})==1: return ('leaf',max(set(y for _,y in rows),key=[y for _,y in rows].count))
 base=ent(rows); best=None; bestgain=0
 keys=rows[0][0].keys()
 for k in keys:
  vals={r[0][k] for r in rows}
  if len(vals)<2: continue
  gain=base-sum((len([1 for r in rows if r[0][k]==v])/len(rows))*ent([r for r in rows if r[0][k]==v]) for v in vals)
  if gain>bestgain: bestgain=gain; best=(k,vals)
 if not best: return ('leaf',max(set(y for _,y in rows),key=[y for _,y in rows].count))
 k,vals=best; kids={}
 for v in vals:
  sub=[r for r in rows if r[0][k]==v]
  kids[v]=build(sub,depth+1,maxd) if sub else ('leaf','r')
 return ('node',k,kids)
def pred(t,f):
 while t[0]=='node':
  k,kids=t[1],t[2]; t=kids.get(f[k],('leaf','r'))
 return t[1]
def rows(path,learn_rows,rules):
 out=[]
 for l in open(path):
  d=json.loads(l); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  vals={'g':g.solve(d['question']),'r':r.solve(d['question'],rules),'c':c.solve(d['question'],learn_rows)}
  good=[k for k in ['g','r','c'] if vals[k] is not None and abs(float(vals[k])-gold)<1e-6]
  y=good[0] if good else 'r'
  out.append((feats(d['question'],vals),y,vals,gold))
 return out
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--dev',default='tests/data/gsm8k_dev200.jsonl'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 lr=c.train_rows(a.train); rules=r.train_rules(a.train); tr=rows(a.dev,lr,rules); t=build([(f,y) for f,y,_,_ in tr])
 ok=0;n=0
 for f,y,vals,gold in rows(a.test,lr,rules):
  n+=1; k=pred(t,f); v=vals[k]
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(f'{a.test}: {ok}/{n}')
if __name__=='__main__': main()
