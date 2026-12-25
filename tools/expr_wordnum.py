#!/usr/bin/env python3
"""v0.16a 数词解析：把题干里的英文数词（one/two/.../dozen/half/third 等）
转成数字加入 DP 候选池。纯符号，不查答案。"""
import re

WORDS={'zero':0,'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,
 'eleven':11,'twelve':12,'thirteen':13,'fourteen':14,'fifteen':15,'sixteen':16,'seventeen':17,'eighteen':18,'nineteen':19,
 'twenty':20,'thirty':30,'forty':40,'fifty':50,'sixty':60,'seventy':70,'eighty':80,'ninety':90,'hundred':100,'thousand':1000}

def word_numbers(q):
 """返回题干中数词对应的数值列表（按出现顺序）。"""
 out=[]
 for w in re.findall(r'\b[a-z]+\b',q.lower()):
  if w in WORDS: out.append(float(WORDS[w]))
 return out

def all_numbers(q):
 """数字（含小数/千分位）+ 数词，按题干出现顺序。"""
 toks=re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?",q)
 out=[]
 for t in toks:
  if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',t): out.append(float(t.replace(',','')))
  elif t.lower() in WORDS: out.append(float(WORDS[t.lower()]))
 return out
