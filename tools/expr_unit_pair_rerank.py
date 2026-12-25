#!/usr/bin/env python3
"""v0.16a 单位对 + 数值结构混合特征（干净协议）：
在 feats2 基础上加入：每个候选叶子的单位对（父算子左右单位兼容性）特征，
单位标注用窗口启发式 + link 回退，但只保留“高置信度”单位（已知 UNITS 列表里的词，
不采用 link 回退的任意名词），避免上轮 link 噪声。train6000 训练，val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2, expr_units as eu
from sklearn.ensemble import HistGradientBoostingClassifier

def unit_pair_feats(q,e,nu):
 """对每个内部节点：左右操作数的单位组合特征（是否同类/是否纯数/是否未知）。"""
 try: t=ast.parse(e,mode='eval').body
 except Exception: return [0.0]*6
 def prop(n):
  if isinstance(n,ast.Constant):
   u=eu.unit_of_leaf(float(n.value),nu); return u,0.0
  if isinstance(n,ast.UnaryOp): return prop(n.operand)
  if isinstance(n,ast.BinOp):
   ul,sl=prop(n.left); ur,sr=prop(n.right)
   o=type(n.op)
   same=float(ul==ur and ul!='?')
   unknown=float(ul=='?' or ur=='?')
   pure=float(ul=='num' or ur=='num')
   if o is ast.Mult: s=sl+sr+(1.0 if (ul=='num')^(ur=='num') else 0.0)
   elif o is ast.Div: s=sl+sr+(1.0 if ul==ur else 0.0)
   else: s=sl+sr+same
   if o is ast.Add or o is ast.Sub:
    u=ul if ul!='?' else ur
   elif o is ast.Mult:
    u='num' if (ul=='num' and ur=='num') else ('?' if '?' in (ul,ur) else (ur if ul=='num' else (ul if ur=='num' else 'compound')))
   elif o is ast.Div:
    u='num' if (ul==ur or ur=='num') else '?'
   else: u='?'
   return u,s+(0.0 if unknown else 1.0)+(0.5 if pure else 0.0)
  return '?',0.0
 u,s=prop(t)
 return [s, float(u=='num'), float(u=='?'), float(u=='compound'), float(u=='percent'), float(u!='?')]

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 def fv(q,v,e,ns):
  nu=eu.num_units(q)
  return f2.feats2(q,v,e,ns)+unit_pair_feats(q,e,nu)
 X=[];Y=[]
 for q,g in load(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(fv(q,v,e,ns)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([fv(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
