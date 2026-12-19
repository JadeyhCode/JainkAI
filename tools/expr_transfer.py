#!/usr/bin/env python3
"""v0.16a procedure transfer：找 train 相似题，把它的最终表达式里的数字按位置映射到本题数字，求值。
纯符号（TF-IDF 检索 + AST 替换），不查答案。train 检索，locked 只验收。"""
import ast,json,re,sys
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]

def last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def substitute(e, mapping):
 """把表达式里的数字常量按值映射成新数字；无法映射返回 None。"""
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   v=round(float(n.value),6)
   if v in mapping: return ast.Constant(value=mapping[v])
   return n
  if isinstance(n,ast.UnaryOp):
   n.operand=rec(n.operand); return n
  if isinstance(n,ast.BinOp):
   n.left=rec(n.left); n.right=rec(n.right); return n
  return n
 t=rec(t)
 try: return ast.unparse(t)
 except Exception: return None

def build_map(train_q, test_q, train_expr):
 """按 train 题干数字出现顺序 -> test 题干数字出现顺序映射；数目不同则失败。"""
 tn=nums(train_q); qn=nums(test_q)
 if len(tn)!=len(qn): return None
 m={}
 for a,b in zip(tn,qn): m[round(a,6)]=b
 return m

class Transfer:
 def __init__(self,train_path='/mnt/models/v16a/train6000_clean.jsonl',k=5):
  self.rows=[]
  for l in open(train_path):
   try: d=json.loads(l)
   except: continue
   e=last_expr(d['answer'])
   if not e: continue
   self.rows.append((d['question'],e))
  self.vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True)
  self.M=self.vec.fit_transform([q for q,_ in self.rows])
  self.k=k; self._cache={}
 def candidates(self,q):
  if q in self._cache: return self._cache[q]
  qn=nums(q)
  v=self.vec.transform([q]); sims=(self.M@v.T).toarray().ravel()
  idx=sims.argsort()[::-1][:self.k]
  out={}
  for i in idx:
   tq,te=self.rows[i]
   if len(nums(tq))!=len(qn): continue
   m=build_map(tq,q,te)
   if not m: continue
   ne=substitute(te,m)
   if not ne: continue
   try: val=float(eval(ne,{'__builtins__':{}},{}))
   except Exception: continue
   out.setdefault(round(val,6),ne)
  self._cache[q]=out
  return out

if __name__=='__main__':
 tr=Transfer()
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0;extra=0
  for r in rows:
   q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
   cands=tr.candidates(q)
   n+=1
   h=any(abs(v-g)<1e-6 for v in cands)
   hit+=h
  print(p,'transfer oracle',hit,'/',n)
