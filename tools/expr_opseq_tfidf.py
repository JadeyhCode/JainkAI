#!/usr/bin/env python3
"""v0.16a 算子序列 TF-IDF 分类器：从 train worked traces 学 题干 -> 最终表达式算子序列。
用 TF-IDF(1-2gram) + 逻辑回归；输出每个候选表达式的 opseq 概率/排名特征。
纯符号，不碰 locked。"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]

def _last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 s=rec(t)
 return s if s else None

def question_sentence(q):
 # 取最后一个问句（含 how/what/... 的句子）
 parts=re.split(r'(?<=[.?!])\s+',q.strip())
 for p in reversed(parts):
  if p.strip().endswith('?'): return p
 return parts[-1] if parts else q

def train(path='/mnt/models/v16a/train_dev_full.jsonl'):
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  e=_last_expr(d['answer'])
  if not e: continue
  s=opseq(e)
  if s is None: continue
  q=d['question']
  X.append(question_sentence(q)+' || '+q); Y.append(s)
 return X,Y

class OpModel:
 def __init__(self,train_path='/mnt/models/v16a/train_dev_full.jsonl'):
  X,Y=train(train_path)
  self.vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True,min_df=2)
  self.M=self.vec.fit_transform(X)
  self.clf=LogisticRegression(max_iter=500,C=2.0,class_weight='balanced').fit(self.M,Y)
  self.classes=list(self.clf.classes_); self._cache={}
 def probs(self,q):
  if q in self._cache: return self._cache[q]
  v=self.vec.transform([question_sentence(q)+' || '+q])
  P=self.clf.predict_proba(v)[0]
  d={c:float(p) for c,p in zip(self.classes,P)}
  self._cache[q]=d
  return d
 def feats(self,q,e):
  s=opseq(e)
  d=self.probs(q)
  if s is None or s not in d: return [0.0]*6
  order=sorted(d,key=lambda k:-d[k])
  rank=order.index(s) if s in order else len(order)
  p=d[s]
  return [p, float(np.log(p+1e-9)), float(rank==0), float(rank<3), float(1.0/(1+rank)), float(p==max(d.values()))]

if __name__=='__main__':
 m=OpModel()
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0;top3=0
  for r in rows:
   q=r['question']; e=_last_expr(r['answer']); s=opseq(e)
   d=m.probs(q); order=sorted(d,key=lambda k:-d[k])
   n+=1; hit+=order[0]==s; top3+=s in order[:3]
  print(p,'opseq top1',hit,'/',n,'top3',top3)
