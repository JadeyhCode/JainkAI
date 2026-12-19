#!/usr/bin/env python3
"""v0.16a 特征集10：feats2 + 简单聚合匹配特征。
候选值是否等于题干数字的常见聚合（和/差/积/商/最大/最小/两两组合），
这些都是纯符号的候选“模式匹配”特征，不查答案。"""
import itertools,math,sys
sys.path.insert(0,'tools')
import expr_feats2 as f2

def _match(v,x):
 return abs(v-x)<1e-6

def agg_feats(v,ns):
 ns=list(ns)
 if not ns: return [0.0]*14
 out=[]
 out.append(float(_match(v,sum(ns))))
 out.append(float(_match(v,sum(ns[1:]))))
 out.append(float(_match(v,ns[0]-sum(ns[1:]))))
 out.append(float(_match(v,max(ns))))
 out.append(float(_match(v,min(ns))))
 out.append(float(_match(v,max(ns)-min(ns))))
 out.append(float(_match(v,ns[0]*ns[1])) if len(ns)>=2 else 0.0)
 out.append(float(_match(v,ns[0]/ns[1])) if len(ns)>=2 and ns[1] else 0.0)
 # 两两 和/积/差/商
 pairs=list(itertools.combinations(ns,2))[:12]
 out.append(float(any(_match(v,a+b) for a,b in pairs)))
 out.append(float(any(_match(v,a*b) for a,b in pairs)))
 out.append(float(any(_match(v,abs(a-b)) for a,b in pairs)))
 out.append(float(any(_match(v,a/b) for a,b in pairs if b)))
 # 三数：和、积
 if len(ns)>=3:
  tri=list(itertools.combinations(ns,3))[:8]
  out.append(float(any(_match(v,a+b+c) for a,b,c in tri)))
  out.append(float(any(_match(v,a*b*c) for a,b,c in tri)))
 else:
  out.extend([0.0,0.0])
 return out

def feats10(q,v,e,n):
 return f2.feats2(q,v,e,n)+agg_feats(v,n)
