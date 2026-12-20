#!/usr/bin/env python3
"""v0.16a 根算子概率作为 feats2 rerank 特征（干净协议）：
根算子分类器（train6000 的 gold 终式根算子，TF-IDF+树词性特征 → LR）输出 5 类概率；
候选表达式的根算子对应概率作为附加特征，与 feats2 一起训练 HistGB（train6000 3 种子）。
val/locked 只验收。"""
import argparse,ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.ensemble import HistGradientBoostingClassifier

def rootop(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 if isinstance(t,ast.BinOp): return {ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(t.op))
 if isinstance(t,ast.Constant): return 'leaf'
 return None

def last_expr(a):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',a); return ms[-1] if ms else None

def tree_feats(trees):
 if not trees: return ''
 toks=[]
 for t in trees:
  toks+=re.findall(r'([A-Za-z]+)\.([a-z]+)',t)
 return ' '.join(w+'_'+p for w,p in toks)

def load_plain(p):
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
 # 根算子分类器训练数据（含树特征）
 trees={}
 for l in open('/mnt/models/v16a/train_trees2.jsonl'):
  try: d=json.loads(l)
  except: continue
  trees[d['question']]=d.get('trees',[])
 tr=[]
 for l in open(a.train):
  try: d=json.loads(l)
  except: continue
  e=last_expr(d['answer'])
  if not e: continue
  r=rootop(e)
  if r: tr.append((d['question']+' '+tree_feats(trees.get(d['question'])),r))
 vec=TfidfVectorizer(ngram_range=(1,2),sublinear_tf=True,min_df=2)
 Xr=vec.fit_transform([q for q,_ in tr]); yr=[r for _,r in tr]
 rclf=LogisticRegression(max_iter=400,class_weight='balanced').fit(Xr,yr)
 classes=list(rclf.classes_)
 print('rootop classes',classes,file=sys.stderr)
 def rprobs(q,tf):
  p=rclf.predict_proba(vec.transform([q+' '+tf]))[0]
  d={classes[i]:float(p[i]) for i in range(len(classes))}
  return [d.get(o,0.0) for o in '+-*/']+[d.get('leaf',0.0)]
 def feat(q,v,e,ns,rp):
  ro=rootop(e)
  idx={'+':0,'-':1,'*':2,'/':3,'leaf':4}.get(ro,4)
  return f2.feats2(q,v,e,ns)+rp+[float(rp[idx]), float(ro in ('+','-')), float(ro in ('*','/'))]
 # 测试树特征
 test_trees={}
 for l in open('/mnt/models/v16a/locked_trees2.jsonl'):
  try: d=json.loads(l)
  except: continue
  test_trees[d['question']]=d.get('trees',[])
 val_trees={}
 for l in open('/mnt/models/v16a/dev_trees2.jsonl'):
  try: d=json.loads(l)
  except: continue
  val_trees[d['question']]=d.get('trees',[])
 # 训练 rerank
 X=[];Y=[]
 for q,g in load_plain(a.train):
  ns=dp.numbers(q); allv=dp.enum(ns,4)
  if not allv: continue
  rp=rprobs(q,tree_feats(trees.get(q)))
  for v,e in allv.items():
   if abs(v)>1e9: continue
   X.append(feat(q,v,e,ns,rp)); Y.append(1 if abs(v-g)<1e-6 else 0)
 X=np.array(X);Y=np.array(Y); print('rows',len(X),flush=True)
 clfs=[HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s).fit(X,Y) for s in seeds]
 for name,path,tt in [('val',a.val,val_trees),('test',a.test,test_trees)]:
  ok=0;n=0;orc=0
  for q,g in load_plain(path):
   ns=dp.numbers(q); allv=dp.enum(ns,4)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   rp=rprobs(q,tree_feats(tt.get(q)))
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([feat(q,v,e,ns,rp) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   ok+=abs(cs[int(np.argmax(p))][0]-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}),flush=True)
if __name__=='__main__': main()
