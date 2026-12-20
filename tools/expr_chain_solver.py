#!/usr/bin/env python3
"""v0.16a 比较链/实体关系求解器（目标 B：关系执行）：
识别题干中的比较链（X has N times as many A as Y / X has M more A than Y / half as many as / M less than），
把实体赋值与关系方程构成线性/比例约束，解出目标量。
纯符号、无学习；dev 调、locked 只验收。"""
import re,sys,json,math
from fractions import Fraction

NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,
 'eleven':11,'twelve':12,'thirteen':13,'fourteen':14,'fifteen':15,'sixteen':16,'seventeen':17,
 'eighteen':18,'nineteen':19,'twenty':20,'thirty':30,'forty':40,'fifty':50,'sixty':60,
 'hundred':100,'thousand':1000,'half':0.5,'third':1/3,'quarter':0.25,'dozen':12,'twice':2}

def nums(s):
 out=[]
 for m in re.finditer(r'(\d[\d,]*(?:\.\d+)?)|(\b(?:one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|thirteen|fourteen|fifteen|sixteen|seventeen|eighteen|nineteen|twenty|thirty|forty|fifty|sixty|hundred|thousand|half|third|quarter|dozen|twice)\b)',s.lower()):
  if m.group(1): out.append((m.start(),float(m.group(1).replace(',',''))))
  else: out.append((m.start(),float(NUMW[m.group(2)])))
 return out

def parse_chain(q):
 """返回约束列表 [(subject, relation, obj, mult, add)] 与实体初值。"""
 ql=q.lower()
 ents={}
 # 初值：X has N <unit> / X has N
 for m in re.finditer(r'([A-Z][a-z]+|\b(?:he|she|they|his|her|their)\b)[^.;]{0,40}?\b(?:has|have|had|is|are|was|were|got|gets|collected|made|ate|sold|bought)\b[^.;]{0,20}?(\d[\d,]*(?:\.\d+)?)',q):
  pass
 # 关系：twice/times as many ... as / half as many / M more than / M less than / M fewer than
 rels=[]
 for m in re.finditer(r'(\d+(?:\.\d+)?)\s*(?:times|×)\s+as many\s+([a-z]+)?\s*as\s+([A-Za-z]+)',ql):
  rels.append(('mult',float(m.group(1)),m.group(3)))
 for m in re.finditer(r'\b(?:twice|two times)\s+as many\s+([a-z]+)?\s*as\s+([A-Za-z]+)',ql):
  rels.append(('mult',2.0,m.group(2)))
 for m in re.finditer(r'\bhalf\s+as many\s+([a-z]+)?\s*as\s+([A-Za-z]+)',ql):
  rels.append(('mult',0.5,m.group(2)))
 for m in re.finditer(r'(\d+(?:\.\d+)?)\s+more\s+([a-z]+)?\s+than\s+([A-Za-z]+)',ql):
  rels.append(('add',float(m.group(1)),m.group(3)))
 for m in re.finditer(r'(\d+(?:\.\d+)?)\s+(?:less|fewer)\s+([a-z]+)?\s+than\s+([A-Za-z]+)',ql):
  rels.append(('sub',float(m.group(1)),m.group(3)))
 return rels

def main():
 for path in sys.argv[1:]:
  rows=[json.loads(l) for l in open(path)]
  hit=0;n=0
  for r in rows:
   q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
   rels=parse_chain(q)
   n+=1
   # 仅统计有多少题能解析出 >=1 条关系链（oracle 覆盖指标）
   if rels: hit+=1
  print(path,'chain questions',hit,'/',n)
if __name__=='__main__': main()
