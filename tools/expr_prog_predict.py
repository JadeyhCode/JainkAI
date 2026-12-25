#!/usr/bin/env python3
"""v0.16a 程序预测（结构化预测，不排序候选）：
从 train worked traces 的最终表达式构造程序：
  数字 -> 题干数字的首次出现位置索引（#0,#1,...）；题干没有的常量保留字面值。
用 TF-IDF + 逻辑回归从题干预测程序（多类分类），测试时把程序按位置代回题干数字求值。
纯符号，train 学，val/locked 只验收。"""
import argparse,ast,json,re,sys,collections
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())
def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]
def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def program(e,q):
 """表达式 -> 程序字符串（数字换成 #i 或字面值）。"""
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 ns=nums(q)
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   v=round(float(n.value),6)
   for i,y in enumerate(ns):
    if abs(y-v)<1e-9: return f'#{i}'
   return repr(float(n.value))
  if isinstance(n,ast.UnaryOp): return 'u'+rec(n.operand)
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return '('+rec(n.left)+o+rec(n.right)+')'
  return '?'
 return rec(t)

def run_program(prog,q):
 ns=nums(q)
 try:
  e=re.sub(r'#(\d+)',lambda m: repr(ns[int(m.group(1))]) if int(m.group(1))<len(ns) else '1e9',prog)
  return float(eval(e,{'__builtins__':{}},{}))
 except Exception: return None

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--min-freq',type=int,default=2)
 a=ap.parse_args()
 rows=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  p=program(e,d['question'])
  if not p or '#' not in p: continue
  rows.append((d['question'],p))
 c=collections.Counter(p for _,p in rows)
 keep={p for p,n in c.items() if n>=a.min_freq}
 rows=[(q,p) for q,p in rows if p in keep]
 print('programs',len(rows),'classes',len(keep),'top',c.most_common(5),file=sys.stderr)
 vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True,min_df=2)
 X=vec.fit_transform([q for q,_ in rows])
 clf=LogisticRegression(max_iter=500,C=2.0,class_weight='balanced').fit(X,[p for _,p in rows])
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for l in open(path):
   try: d=json.loads(l)
   except: continue
   q=d['question']; m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
   if not m: continue
   g=float(m.group(1).replace(',','')); n+=1
   pr=clf.predict(vec.transform([q]))[0]
   v=run_program(pr,q)
   ok+= v is not None and abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok}))
if __name__=='__main__': main()
