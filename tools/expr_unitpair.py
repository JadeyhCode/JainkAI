#!/usr/bin/env python3
"""v0.16a 依存单位对特征：从 trees2 依存树抽 (number→unit, number→verb) 对，
对每个 DP 候选表达式的叶子做“单位签名”特征：
- 候选叶子涉及哪些单位（multi/div 等运算是否单位相容）
- 表达式结果的单位是否与问句目标单位一致
纯符号（依存树 + 单位传播规则），不查答案。"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')

UNITS=['dollar','dollars','cent','cents','egg','eggs','cookie','cookies','hour','hours','minute','minutes',
 'day','days','week','weeks','month','months','year','years','mile','miles','meter','meters','foot','feet',
 'pound','pounds','kg','kilogram','kilograms','liter','liters','apple','apples','student','students',
 'people','ticket','tickets','book','books','pen','pens','pencil','pencils','bolt','bolts','cup','cups',
 'bag','bags','box','boxes','pack','packs','slice','slices','piece','pieces','item','items','pair','pairs',
 'child','children','kid','kids','friend','friends','car','cars','room','rooms','table','tables','chair','chairs',
 'shirt','shirts','pant','pants','shoe','shoes','hat','hats','flower','flowers','tree','trees','plant','plants',
 'page','pages','word','words','point','points','game','games','marble','marbles','candy','candies',
 'sticker','stickers','ounce','ounces','gram','grams','second','seconds','km','kilometer','kilometers',
 'tray','trays','batch','batches','beds','bed','acres','acre','gallon','gallons','widgets','widget']

def strip_pos(w):
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',w): return w
 return re.split(r'[.\x5c]',w)[0]

def num_unit_map(tree_str):
 """从一棵依存树（括号字符串）抽 number -> unit 映射（叶值 -> 单位字符串）。"""
 out={}
 # 找所有 "N unit.n" 形式的连续对（数字后跟单位名词）
 toks=re.findall(r'\d[\d,]*(?:\.\d+)?|[A-Za-z.{}-]+',tree_str)
 for i,t in enumerate(toks):
  if not re.fullmatch(r'\d[\d,]*(?:\.\d+)?',t): continue
  v=float(t.replace(',',''))
  for j in range(i+1,min(i+4,len(toks))):
   w=strip_pos(toks[j]).lower()
   if w in UNITS: out[v]=w.rstrip('s') if w!='feet' else 'foot'; break
   if w in ('of','the','a','an','is','are','and','in','to','at','for','on','with','per','each'): continue
 return out

def q_target_unit(q):
 low=q.lower()
 if '$' in q or 'cost' in low or 'price' in low or 'pay' in low or 'earn' in low or 'spent' in low: return 'dollar'
 for u in UNITS:
  if re.search(r'\b'+re.escape(u)+r's?\b',low): return u.rstrip('s') if u!='feet' else 'foot'
 return '?'

def leaf_units(e,num_units):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 lv=rec(t)
 return [num_units.get(round(x,6),'?') for x in lv]

def unit_pair_feats(q,e,ns,num_units,target_unit):
 lu=leaf_units(e,num_units)
 known=[u for u in lu if u!='?']
 # 单位多样性
 ntypes=len(set(known))
 # 加减：要求两边单位相同（未知除外）
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*8
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   return num_units.get(round(float(n.value),6),'?')
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp):
   ul=rec(n.left); ur=rec(n.right)
   if isinstance(n.op,(ast.Add,ast.Sub)) and ul!='?' and ur!='?' and ul!=ur: return 'MISMATCH'
   if isinstance(n.op,ast.Mult): return 'compound'
   if isinstance(n.op,ast.Div): return ul if ur=='?' else (ul if ur=='num' else 'compound')
   return ul or ur
  return '?'
 r=rec(t)
 match=float(target_unit!='?' and r==target_unit)
 mismatch=float(r=='MISMATCH')
 return [float(ntypes), float(ntypes<=1), float(mismatch), match,
         float(r=='compound'), float(len(known)), float(target_unit!='?'), float(r!='?')]
