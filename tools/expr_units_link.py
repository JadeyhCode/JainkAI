#!/usr/bin/env python3
"""v0.16a 单位标注 v2：窗口启发式（expr_units.num_units）为主，
未知单位用 link-grammar 依存链接（数字直连的名词 token）回退。
仅纯符号，无学习。"""
import re,sys,json
sys.path.insert(0,'tools')
import expr_units as eu
from link_dep import strip_pos
STOPW={'the','a','an','and','of','to','in','on','at','for','with','is','are','was','were','be',
 'has','have','had','how','many','much','that','this','it','its','than','as','do','does','did',
 'he','she','they','his','her','their','there','then','if','or','but','not','no','more','less'}

def link_units(q,clause_links):
 out={}
 for ls in clause_links or []:
  for a,k,b in ls:
   for x,y in ((a,b),(b,a)):
    xs=strip_pos(x)
    if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',xs):
     v=float(xs.replace(',',''))
     ys=strip_pos(y).lower()
     if re.fullmatch(r'[a-z]+',ys) and ys not in STOPW:
      out.setdefault(round(v,6),ys.rstrip('s'))
 return out

def num_units2(q,clause_links=None):
 nu=eu.num_units(q)
 lu=link_units(q,clause_links) if clause_links else {}
 out=[]
 for v,u,i in nu:
  if u=='?':
   u=lu.get(round(v,6),'?')
  out.append((v,u,i))
 return out

def load_links(path):
 out={}
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  out[d['question']]=d.get('clause_links',[])
 return out
