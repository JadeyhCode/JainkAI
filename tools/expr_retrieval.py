#!/usr/bin/env python3
"""v0.16a 从 train worked traces 检索相似题，把邻居的算子序列/数字数/表达式形状
作为候选特征（只学算子/形状，不学答案）。train 训练，locked 只验收。"""
import ast,json,re,sys,math,collections
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def toks(q):
 return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]

def opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return ''
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 return rec(t)

def shape(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant): return 'N'
  if isinstance(n,ast.UnaryOp): return 'u'+rec(n.operand)
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return '('+rec(n.left)+o+rec(n.right)+')'
  return '?'
 return rec(t)

def nleaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return 0
 def rec(n):
  if isinstance(n,ast.Constant): return 1
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return 0
 return rec(t)

def gold_final_expr(answer):
 # 取最后一个 <<expr=result>> 的 expr；没有则取 #### 前最后一步
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 if ms: return ms[-1]
 m=re.search(r'####\s*(-?[\d,]+)',answer)
 return None

def load_train(path):
 out=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  e=gold_final_expr(d['answer'])
  if not e: continue
  q=d['question']
  out.append({'q':q,'expr':e,'op':opseq(e),'shape':shape(e),'nl':nleaves(e),'nn':len(re.findall(r'\d[\d,]*(?:\.\d+)?',q))})
 return out

class Retriever:
 def __init__(self,rows,k=15):
  self.rows=rows; self.k=k
  self.vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True)
  self.M=self.vec.fit_transform([r['q'] for r in rows])
  self._cache={}
 def neighbors(self,q):
  if q in self._cache: return self._cache[q]
  v=self.vec.transform([q])
  sims=(self.M@v.T).toarray().ravel()
  idx=sims.argsort()[::-1][:self.k]
  out=[(self.rows[i],float(sims[i])) for i in idx if sims[i]>0.05]
  self._cache[q]=out
  return out
 def feats(self,q,e):
  nb=self.neighbors(q)
  op=opseq(e); sh=shape(e); nl=nleaves(e)
  if not nb: return [0.0]*8
  tot=sum(s for _,s in nb) or 1.0
  agree_op=sum(s for r,s in nb if r['op']==op)/tot
  agree_shape=sum(s for r,s in nb if r['shape']==sh)/tot
  agree_nl=sum(s for r,s in nb if r['nl']==nl)/tot
  agree_op1=sum(s for r,s in nb if r['op'] and op and r['op'][-1:]==op[-1:])/tot
  agree_nn=sum(s for r,s in nb if r['nn']==len(re.findall(r'\d[\d,]*(?:\.\d+)?',q)))/tot
  topsim=nb[0][1]
  best_agree=max((s for r,s in nb if r['op']==op),default=0.0)
  return [agree_op,agree_shape,agree_nl,agree_op1,agree_nn,topsim,best_agree,float(len(nb))]

if __name__=='__main__':
 rows=load_train(sys.argv[1] if len(sys.argv)>1 else '/mnt/models/v16a/train6000_clean.jsonl')
 r=Retriever(rows)
 q='A robe takes 2 bolts of blue fiber and half that much white fiber. How many bolts in total does it take?'
 nb=r.neighbors(q)
 print([(round(s,2),x['expr'][:40]) for x,s in nb[:5]])
 print(r.feats(q,'(2 + 1)'))
