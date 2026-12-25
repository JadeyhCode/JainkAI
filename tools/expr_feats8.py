#!/usr/bin/env python3
"""v0.16a 特征集8：feats2 + 单位 + 隐式常量 + 数字使用位 + 数字位置序。
在 feats2 基础上补上：单位 verifier、隐式常量 cue 特征、数字使用/位置特征。"""
import ast,re,sys
sys.path.insert(0,'tools')
import expr_feats2 as f2, expr_units as eu, expr_feats7 as f7, expr_feats6 as f6

def feats8(q,v,e,n):
 a=f2.feats2(q,v,e,n)
 b=eu.unit_feats(q,e)
 c=f7.feats7(q,v,e,n)
 d=f6.feats6(q,v,e,n)
 # f7 already includes f2+units+implicit; use its tail; f6 tail has usage/position
 return a + b + c[len(a)+len(b):] + d[len(a)+len(b)+len(c)-len(a)-len(b):]
