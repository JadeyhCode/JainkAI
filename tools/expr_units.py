#!/usr/bin/env python3
"""v0.16a 单位/量纲 verifier：从题干给每个数字标单位，再在表达式树上做单位传播，
统计类型违规（同单位才能加减、除数应为纯数/同单位、结果单位是否匹配提问目标）。
纯符号，不查答案。"""
import ast,re,sys

UNITS=['dollars','dollar','cents','cent','eggs','egg','cookies','cookie','hours','hour',
 'minutes','minute','days','day','weeks','week','months','month','years','year','miles','mile',
 'meters','feet','pounds','pound','kg','liters','liter','apples','apple','students','student',
 'people','tickets','ticket','books','book','pens','pen','pencils','pencil','percent',
 'bags','bag','boxes','box','cups','cup','bottles','bottle','slices','slice','pieces','piece',
 'packs','pack','pairs','pair','items','item','kids','kid','children','child','friends','friend',
 'cars','car','trucks','truck','rooms','room','tables','table','chairs','chair','shirts','shirt',
 'pants','pant','shoes','shoe','hats','hat','flowers','flower','trees','tree','plants','plant',
 'pages','page','words','word','points','point','games','game','marbles','marble','candies','candy',
 'stickers','sticker','pencils','pencil','pounds','pound','ounces','ounce','grams','gram',
 'seconds','second','minutes','minute','hours','hour','km','kilometers','kilometer']

def num_units(q):
 """返回 [(value, unit, pos_index)]，按题干出现顺序；unit 未知为 '?'。"""
 toks=re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\$|%",q)
 out=[]
 for i,t in enumerate(toks):
  if not re.fullmatch(r'\d[\d,]*(?:\.\d+)?',t): continue
  v=float(t.replace(',',''))
  unit='?'
  # 前一个 token 是 $ -> dollars
  if i>0 and toks[i-1]=='$': unit='dollars'
  elif i+1<len(toks) and toks[i+1]=='%': unit='percent'
  else:
   for j in range(i+1,min(i+4,len(toks))):
    w=toks[j].lower()
    if w in UNITS:
     unit=w.rstrip('s'); break
    if w in ('of','the','a','an','is','are','and','in','to','at','for','on','with'): continue
  out.append((v,unit,i))
 return out

def unit_of_leaf(v,nu):
 for x,u,i in nu:
  if abs(x-v)<1e-9: return u
 return '?'

def _prop(n,nu):
 """返回 (unit, violations, is_literal)。unit: 字符串或 'num'（纯数）。"""
 if isinstance(n,ast.Constant):
  return unit_of_leaf(float(n.value),nu),0,True
 if isinstance(n,ast.UnaryOp):
  u,v,_=_prop(n.operand,nu); return u,v,False
 if isinstance(n,ast.BinOp):
  ul,vl,_=_prop(n.left,nu); ur,vr,_=_prop(n.right,nu)
  viol=vl+vr; lit=0
  if isinstance(n.op,ast.Add) or isinstance(n.op,ast.Sub):
   if ul!='?' and ur!='?' and ul!=ur and 'percent' not in (ul,ur):
    viol+=1
   u=ul if ul!='?' else ur
  elif isinstance(n.op,ast.Mult):
   if ul=='?' or ur=='?': u='?'
   elif ul=='num': u=ur
   elif ur=='num': u=ul
   else: u='compound'
  elif isinstance(n.op,ast.Div):
   if ur=='?': u='?'
   elif ul==ur: u='num'
   elif ur=='num': u=ul
   else: u='compound'
  else: u='?'
  return u,viol,False
 return '?',0,False

def unit_feats(q,e,nu=None):
 """返回 [violations, frac_violation, result_matches_target, has_unknown]"""
 if nu is None: nu=num_units(q)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*4
 u,viol,_=_prop(t,nu)
 n_nodes=0
 def cnt(n):
  if isinstance(n,ast.BinOp): return 1+cnt(n.left)+cnt(n.right)
  if isinstance(n,ast.UnaryOp): return cnt(n.operand)
  return 0
 n_nodes=cnt(t)
 ql=q.lower()
 target='?'
 if '$' in q or 'cost' in ql or 'price' in ql or 'pay' in ql or 'earn' in ql or 'spent' in ql or 'spend' in ql: target='dollar'
 elif 'how many' in ql: target='count'
 elif 'how much' in ql: target='amount'
 elif 'how long' in ql or 'how many hours' in ql: target='time'
 match=1.0 if (target=='?' or u=='?' ) else (1.0 if (u in ('dollar','dollars') and target=='dollar') or (target=='count' and u not in ('dollar','percent')) or (target=='time' and u in ('hour','minute','day','week','month','year','second')) else 0.0)
 return [float(viol), float(viol)/max(1,n_nodes), match, float(u=='?')]

if __name__=='__main__':
 q='A shirt costs $20 and 3 friends each buy 2 shirts. How much do they pay?'
 print(num_units(q))
 for e in ['(20 * 3)','(20 + 3)','((20 * 3) * 2)','(20 * (3 * 2))']:
  print(e, unit_feats(q,e))
