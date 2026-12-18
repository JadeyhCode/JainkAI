#!/usr/bin/env python3
"""v0.16a 高效 CYK：span-cell chart + 二元语法；测解析覆盖率。"""
import re,sys,json
UNITS=set('dollars dollar cents cent eggs egg cookies cookie hours hour minutes minute days day weeks week miles mile meters feet pounds pound kg liters liter apples apple students student people tickets ticket books book pens pen pencils pencil'.split())
VERBS=set('cost costs paid pay pays buys buy bought sells sold eats ate gave gives used uses spent left remain remains is are takes take makes make earns earn works work travels travel has have had do does did need needs get gets got wants want likes like lives live'.split())
PREPS=set('per each of for in on at to with from by'.split())
DETS=set('a an the some each every'.split())
PRONS=set('he she it they we i his her their its'.split())
ADJS=set('more less many few total half twice'.split())
def tag(w):
 l=w.lower()
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',w): return 'NUM'
 if l in UNITS: return 'UNIT'
 if l in VERBS: return 'V'
 if l in PREPS: return 'P'
 if l in DETS: return 'DET'
 if l in PRONS: return 'PRO'
 if l in ADJS: return 'ADJ'
 if l in ('%','percent'): return 'PCT'
 if len(l)>3 and (l.endswith('s') or l.endswith('ed') or l.endswith('ing')): return 'V'
 return 'NOUN'
RULES=[('NP',('NUM','UNIT')),('NP',('DET','NOUN')),('NP',('ADJ','NOUN')),('VP',('V','NP')),('PP',('P','NP')),('S',('NP','VP')),('S',('S','PP')),('VP',('V','PP'))]
def parse(tokens):
 n=len(tokens); cell={}
 def put(i,j,c):
  if c not in cell.setdefault((i,j),set()): cell[(i,j)].add(c); return True
  return False
 for i,w in enumerate(tokens):
  t=tag(w); put(i,i+1,t)
  if t=='NUM': put(i,i+1,'NP')
  if t=='V': put(i,i+1,'VP')
 changed=True
 while changed:
  changed=False
  for i in range(n-1):
   for j in range(i+2,n+1):
    for k in range(i+1,j):
     A=cell.get((i,k),()); B=cell.get((k,j),())
     for head,rhs in RULES:
      if rhs[0] in A and rhs[1] in B:
       if put(i,j,head): changed=True
 # closure for S PP: S span may be built after; repeat above loop handles
 return cell
def covered(q):
 clauses=re.split(r'[.?!]',q)
 for cl in clauses:
  toks=re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\$|%",cl)
  if not toks: continue
  c=parse(toks)
  if c.get((0,len(toks))) and 'S' in c[(0,len(toks))]: return True
 return False
def main():
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p) if l.strip()]; ok=0
  for d in rows: ok+=covered(d['question'])
  print(p,ok,'/',len(rows))
if __name__=='__main__': main()
