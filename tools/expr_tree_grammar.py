#!/usr/bin/env python3
"""v0.16a 表达式树 PCFG 打分（目标 B：grammar 评分）：
从 train6000 的 gold 表达式（worked trace 终式）学一棵概率上下文无关文法：
  非终结符 = 子树根算子（+,-,*,/,leaf），产生式 = op -> (child_op, child_op) 及 op -> leaf；
叶子带特征类（题干数字 / 常量 / 重复数）。候选表达式按其推导概率打分（对数概率和），
作为特征加入 feats2 rerank。train 学，val/locked 只验收。"""
import argparse,ast,json,re,sys,collections,math,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
OPLIST=['+','-','*','/']

def numset(q): return set(round(x,6) for x in dp.numbers(q))

def tree_sig(e,q):
 """返回树的递归结构签名与叶子类。"""
 qs=numset(q)
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant):
   v=round(float(n.value),6)
   cls='q' if v in qs else 'c'
   return ('L',cls)
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp):
   o=OPS.get(type(n.op),'?')
   return (o,rec(n.left),rec(n.right))
  return ('?','?')
 return rec(t)

def learn_grammar(rows,max_n=4):
 prod=collections.defaultdict(collections.Counter)  # parent -> Counter(child pairs)
 leafc=collections.defaultdict(collections.Counter)
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  golds=[e for v,e in allv.items() if abs(v-g)<1e-6]
  if not golds: continue
  sig=tree_sig(golds[0],q)
  if sig is None: continue
  def walk(s,parent):
   if s[0]=='L':
    leafc[parent][s[1]]+=1; return
   prod[parent][(s[1][0],s[2][0])]+=1
   walk(s[1],s[0]); walk(s[2],s[0])
  walk(sig,'ROOT')
 return prod,leafc

def logp(sig,prod,leafc,eps=1e-6):
 if sig is None: return 0.0
 def walk(s,parent):
  if s[0]=='L':
   c=leafc[parent]; tot=sum(c.values())+eps*2
   return math.log((c.get(s[1],0)+eps)/tot)
  c=prod[parent]; tot=sum(c.values())+eps*2
  p=(c.get((s[1][0],s[2][0]),0)+eps)/tot
  return math.log(p)+walk(s[1],s[0])+walk(s[2],s[0])
 return walk(sig,'ROOT')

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
 ap.add_argument('--mode',default='feature',choices=['feature','only'])
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 tr=load(a.train)
 prod,leafc=learn_grammar(tr)
 print('grammar productions',len(prod),'parents',list(prod)[:5],file=sys.stderr)
 def gfeat(q,e):
  sig=tree_sig(e,q); return [logp(sig,prod,leafc)]
 # 单看 grammar 排序（无模型）
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   best=max(cs,key=lambda c: gfeat(q,c[1])[0])
   ok+=abs(best[0]-g)<1e-6
  print(name,'grammar-only',ok,'/',n,'oracle',orc,flush=True)
 if a.mode=='only': return
 # feats2 + grammar 特征
 X=[];Y=[]
 for q,g in tr:
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(f2.feats2(q,v,e,ns)+gfeat(q,e)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns)+gfeat(q,e) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(name,'feats2+grammar',ok,'/',n,'oracle',orc,flush=True)
if __name__=='__main__': main()
