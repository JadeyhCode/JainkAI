#!/usr/bin/env python3
"""v0.16a 特征集11：feats2 + 题干级特征（数字个数/量级/关键词/问句类型）。
树模型用这些题干级特征做条件分裂，让不同题型用不同的候选决策边界。"""
import math,re,sys
sys.path.insert(0,'tools')
import expr_feats2 as f2

QKEYS=['how many','how much','how long','how far','how old','how fast','how many more','how much more',
 'total','altogether','together','left','remain','remaining','each','per','every','times','twice','half',
 'more than','less than','more','less','difference','average','percent','%','discount','sale','cost','price',
 'paid','pay','spent','spend','sold','sell','bought','buy','gave','give','used','use','earned','earn',
 'share','split','equally','dozen','pair','week','month','year','hour','minute','day','minute','$','/',
 'if','then','after','before','more than twice','half as many','twice as many']

def qfeats(q):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 low=q.lower()
 f=[float(len(ns)), float(len(set(ns)))]
 if ns:
  f += [float(max(ns)), float(min(ns)), float(max(ns)==min(ns)), math.log1p(max(abs(x) for x in ns)),
        math.log1p(sum(abs(x) for x in ns)), float(all(x==int(x) for x in ns)),
        sum(1 for x in ns if x<1), sum(1 for x in ns if x==1), sum(1 for x in ns if x==100),
        sum(1 for x in ns if x==0.5), sum(1 for x in ns if x>1000)]
 else: f += [0.0]*11
 f += [1.0 if k in low else 0.0 for k in QKEYS]
 f += [float(len(q)), float(len(q.split())), float(q.count('?')), float(q.count('$')), float(q.count('%'))]
 return f

def feats11(q,v,e,n):
 return f2.feats2(q,v,e,n)+qfeats(q)
