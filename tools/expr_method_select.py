#!/usr/bin/env python3
"""v0.16a 分题型选择器：
1. 从 train worked traces 学题型（用最终表达式的算子序列的前 1-2 个算子做粗分类，
   例如 '+'=加法题, '-'=减法题, '*'=乘法题, '/'=除法题, '**'/'*/'=多步题）；
2. 训练一个题型分类器（TF-IDF + LR，只用题干）；
3. 每个题型训练一个专属的候选选择器（HistGB on feats2），
   预测时按题型概率融合各专属选择器的分数。
只从 train 学，locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())
def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]

def last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return ''
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 return rec(t)

def method(s):
 """粗题型：按第一个算子和算子个数。"""
 if not s: return 'num'
 if len(s)==1: return s
 return s[0]+'2+' if len(s)>=2 else s

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def load_method(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if e and opseq(e): out.append((d['question'],method(opseq(e))))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 # 题型分类器
 mrows=load_method(a.train)
 vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True,min_df=2)
 M=vec.fit_transform([q for q,_ in mrows])
 clf=LogisticRegression(max_iter=500,C=2.0,class_weight='balanced').fit(M,[m for _,m in mrows])
 classes=list(clf.classes_)
 print('method classes',classes,file=sys.stderr)
 # 每个题型的专属选择器
 rows=load(a.train)
 by_method={c:{'X':[],'Y':[]} for c in classes}
 for q,g in rows:
  mm=clf.predict(vec.transform([q]))[0]
  ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
  for v,e in allv.items():
   if abs(v)>1e9: continue
   by_method[mm]['X'].append(f2.feats2(q,v,e,ns)); by_method[mm]['Y'].append(1 if abs(v-g)<1e-6 else 0)
 sels={}
 for c in classes:
  X=np.array(by_method[c]['X']); Y=np.array(by_method[c]['Y'])
  if len(Y)<50 or Y.sum()<5:
   sels[c]=None; continue
  cs=[]
  for s in seeds[:1]:
   m=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
   m.fit(X,Y); cs.append(m)
  sels[c]=cs
  print(' method',c,'rows',len(Y),'pos',Y.sum(),file=sys.stderr)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0; ok_single=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   probs=clf.predict_proba(vec.transform([q]))[0]
   pm={c:float(p) for c,p in zip(classes,probs)}
   score=np.zeros(len(cs))
   for c in classes:
    if sels[c] is None: continue
    sc=np.mean([m.predict_proba(F)[:,1] for m in sels[c]],axis=0)
    score+=pm[c]*sc
   v=cs[int(np.argmax(score))][0]
   ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
