#!/usr/bin/env python3
"""v0.16a 比较链求解器 v2：解析实体初值与比较关系，解出目标量。
支持模式（dev 设计集驱动）：
  "X has twice/times/half as many A as Y" + "Y has N A" → X
  "X has M more/fewer A than Y" + "Y has N A" → X
  "How many A does X have?" / "How many A do X and Y have together?"
纯符号；dev 调，locked 只验收。"""
import re,sys,json
from fractions import Fraction
NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,
 'eleven':11,'twelve':12,'thirteen':13,'fourteen':14,'fifteen':15,'sixteen':16,'seventeen':17,
 'eighteen':18,'nineteen':19,'twenty':20,'thirty':30,'forty':40,'fifty':50,'sixty':60,
 'hundred':100,'thousand':1000,'half':0.5,'third':1/3,'quarter':0.25,'dozen':12,'twice':2,
 'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10}
NAMES=r'[A-Z][a-z]+|Natalia|Julie|Tim|Martha|Harry|Randy|Sam|Carlos|Mina|Alan|Ben|Laurie|Nick|George|Judy|Axel|Anna|Brian|Bobby|Rick|Henry|John'
def toks(s):
 return [(m.start(),m.group(0)) for m in re.finditer(r'[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\.|,|\?',s)]
def num(s):
 s=s.replace(',','')
 try: return float(s)
 except Exception:
  return NUMW.get(s.lower())
def parse(q):
 """返回 (entities: name->value, relations: [(subj, op, obj, mult, add)], unit)."""
 ql=q
 ents={}; rels=[]
 # 初值：<Name> has/have/had N [unit]  (N 可以是数词)
 for m in re.finditer(r'('+NAMES+r')\s+(?:has|have|had|is|are|was|were|got|gets|collected|made|ate|sold|bought|owns|has a total of|has an?)\s+(\d[\d,]*(?:\.\d+)?|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|thirteen|fourteen|fifteen|sixteen|seventeen|eighteen|nineteen|twenty|thirty|forty|fifty|sixty|hundred|thousand|half|third|quarter|dozen|twice)\b',q):
  v=num(m.group(2))
  if v is not None: ents[m.group(1)]=v
 # 关系：<Name> has (twice|N times|half|N more|N fewer|N less) as many/... than/as <Name>
 pat=r'('+NAMES+r')\s+(?:has|have|had|owns|collected|made|ate|sold|bought|got|gets)\s+(?:a\s+)?(twice|\d+(?:\.\d+)?|half|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|thirteen|fourteen|fifteen|sixteen|seventeen|eighteen|nineteen|twenty|thirty|forty|fifty|sixty|hundred|thousand|third|quarter|dozen)\s*(?:times|×)?\s*(as many\s+[a-z]+\s+as|more\s+[a-z]+\s+than|fewer\s+[a-z]+\s+than|less\s+[a-z]+\s+than|more\s+than|less\s+than|fewer\s+than)\s+('+NAMES+r')'
 for m in re.finditer(pat,q):
  subj=m.group(1); mv=num(m.group(2)); kind=m.group(3).lower(); obj=m.group(4)
  if mv is None: continue
  if 'as many' in kind: rels.append((subj,'mult',obj,mv,0.0))
  elif 'more' in kind: rels.append((subj,'add',obj,1.0,mv))
  else: rels.append((subj,'sub',obj,1.0,mv))
 return ents,rels

def solve(q,ents,rels,rounds=10):
 # 迭代传播
 for _ in range(rounds):
  changed=False
  for subj,op,obj,mv,add in rels:
   if obj in ents and subj not in ents:
    if op=='mult': ents[subj]=ents[obj]*mv
    elif op=='add': ents[subj]=ents[obj]+add
    elif op=='sub': ents[subj]=ents[obj]-add
    changed=True
  if not changed: break
 return ents

def answer(q,ents,rels):
 # 目标：最后一个问句里的实体
 m=re.search(r'how many\s+[a-z]+\s+(?:does|do|did)\s+('+NAMES+r')',q,re.I)
 if m:
  n=m.group(1)
  for k in ents:
   if k.lower()==n.lower(): return ents[k]
  return None
 # total / together / altogether
 if re.search(r'(together|altogether|in all|total)',q,re.I):
  m=re.findall(r'('+NAMES+r')',q)
  names=[]
  for x in m:
   if x in ents and x not in names: names.append(x)
  if names: return sum(ents[x] for x in names)
 return None

def main():
 for path in sys.argv[1:]:
  rows=[json.loads(l) for l in open(path)]
  ok=0;ans=0;n=0;chain=0
  for r in rows:
   q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
   n+=1
   ents,rels=parse(q)
   if not rels: continue
   chain+=1
   e=solve(q,dict(ents),rels)
   v=answer(q,e,rels)
   if v is not None:
    ans+=1; ok+=abs(v-g)<1e-6
  print(path,'chain',chain,'answered',ans,'correct',ok,'/',n)
if __name__=='__main__': main()
