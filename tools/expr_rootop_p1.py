#!/usr/bin/env python3
"""v0.16b P1：根算子预测器（LR 树+题面 TF-IDF 与 结构化 GB 融合）。
训练数据：train6000 的 gold 终式根算子（+,-,*,/,leaf）。
评估：val1473 / locked200 的 top-1 准确率与 top-2 召回。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

KEYS=['total','altogether','together','left','remain','each','per','more than','times','half','twice',
 'percent','how many','how much','in all','every','average','difference','sum','sold','gave',
 'spent','bought','share','discount','cost','price','profit','less than','fewer','equal','split','divide']

def rootop(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 if isinstance(t,ast.BinOp): return {ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(t.op))
 if isinstance(t,ast.Constant): return 'leaf'
 return None

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def qtree(trees):
 if not trees: return ''
 q=trees[-1] if len(trees)>1 else trees[0]
 toks=re.findall(r'([A-Za-z]+)\.([a-z]+)',q)
 return ' '.join(w for w,p in toks)+' '+' '.join(p for w,p in toks)

def qf(q):
 ql=q.lower(); ns=re.findall(r'\d[\d,]*(?:\.\d+)?',q)
 parts=re.split(r'(?<=[.!?])\s+',q.strip()); last=parts[-1].lower() if parts else ql
 return [1.0 if k in ql else 0.0 for k in KEYS]+[
  len(ns),len(q)/100.0,len(parts),float('?' in q),float('how many' in last),
  float('how much' in last),float('in total' in last),float('left' in last or 'remain' in last),
  float('each' in last),float('per' in last),float('more than' in last),float('times' in last),
  float('half' in last),max([float(x.replace(',','')) for x in ns] or [0]),
  float(len(ns)>=3),float(len(ns)>=4)]

def load_trees(p):
 tt={}
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  tt[d['question']]=d.get('trees',[])
 return tt

def build(p,tp):
 tt=load_trees(tp); out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  r=rootop(e)
  if not r: continue
  q=d['question']; out.append((q,q+' '+qtree(tt.get(q,[])),r))
 return out

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train6000_clean.jsonl')
 ap.add_argument('--train-trees',default='/mnt/models/v16a/train_trees2.jsonl')
 a=ap.parse_args()
 tr=build(a.train,a.train_trees)
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 lr=LogisticRegression(max_iter=400,class_weight='balanced').fit(vec.fit_transform([t for _,t,_ in tr]),[r for _,_,r in tr])
 classes=list(lr.classes_)
 gb=HistGradientBoostingClassifier(max_iter=200,learning_rate=0.06,max_depth=5,random_state=1)
 gb.fit(np.array([qf(q) for q,_,_ in tr]),[classes.index(r) for _,_,r in tr])
 print('classes',classes,'train rows',len(tr),file=sys.stderr)
 for name,path,tp in [('val','/mnt/models/v16a/val1473.jsonl','/mnt/models/v16a/dev_trees2.jsonl'),
                      ('locked','tests/data/gsm8k_holdout200.jsonl','/mnt/models/v16a/locked_trees2.jsonl')]:
  rows=build(path,tp)
  Plr=lr.predict_proba(vec.transform([t for _,t,_ in rows]))
  Pgb=gb.predict_proba(np.array([qf(q) for q,_,_ in rows]))
  P=0.5*Plr+0.5*Pgb
  acc=np.mean([classes[int(np.argmax(p))]==r for p,(_,_,r) in zip(P,rows)])
  top2=np.argsort(-P,axis=1)[:,:2]
  rec2=sum(1 for i,(_,_,r) in enumerate(rows) if r in [classes[j] for j in top2[i]])
  print(json.dumps({'set':name,'n':len(rows),'top1':round(float(acc),3),'top2_recall':round(rec2/len(rows),3)}))
if __name__=='__main__': main()
