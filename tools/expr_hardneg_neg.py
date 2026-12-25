#!/usr/bin/env python3
"""v0.16a 只用“真困难负样本”训练：对每题的候选池，只保留 gold 和
模型/特征最像 gold 的若干负候选（例如与 gold 数值接近、结构相似的），
让 rerank 更专注区分近似候选。train+dev 训练，locked 只验收。"""
import argparse,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_dp as dp, expr_feats2 as f2
from sklearn.ensemble import HistGradientBoostingClassifier

def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out

def build(rows,max_n,hard_k):
 X=[];Y=[]
 for q,g in rows:
  ns=dp.numbers(q); allv=dp.enum(ns,max_n)
  cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
  if not cs: continue
  pos=[i for i,(v,e) in enumerate(cs) if abs(v-g)<1e-6]
  if not pos: continue
  # 按与 gold 的相对差排序取最接近的 hard_k 个负样本
  neg=sorted([i for i in range(len(cs)) if i not in pos],key=lambda i: abs(cs[i][0]-g))[:hard_k]
  for i in pos+neg:
   X.append(f2.feats2(q,cs[i][0],cs[i][1],ns)); Y.append(1 if i in pos else 0)
 return np.array(X),np.array(Y)

def main():
 ap=argparse.ArgumentParser()
 ap.add_argument('--train',default='/mnt/models/v16a/train_dev_full.jsonl')
 ap.add_argument('--val',default='/mnt/models/v16a/val1473.jsonl')
 ap.add_argument('--test',default='tests/data/gsm8k_holdout200.jsonl')
 ap.add_argument('--max-n',type=int,default=4)
 ap.add_argument('--hard',type=int,default=8)
 ap.add_argument('--seeds',default='1,2,3')
 a=ap.parse_args()
 seeds=[int(x) for x in a.seeds.split(',')]
 X,Y=build(load(a.train),a.max_n,a.hard)
 print('rows',len(X),'pos',Y.sum(),file=sys.stderr)
 clfs=[]
 for s in seeds:
  c=HistGradientBoostingClassifier(max_iter=150,learning_rate=0.08,max_depth=6,random_state=s)
  c.fit(X,Y); clfs.append(c)
 for name,path in [('val',a.val),('test',a.test)]:
  ok=0;n=0;orc=0
  for q,g in load(path):
   ns=dp.numbers(q); allv=dp.enum(ns,a.max_n)
   if not allv: continue
   n+=1; orc+=any(abs(v-g)<1e-6 for v in allv)
   cs=[(v,e) for v,e in allv.items() if abs(v)<1e9]
   F=np.array([f2.feats2(q,v,e,ns) for v,e in cs])
   p=np.mean([c.predict_proba(F)[:,1] for c in clfs],axis=0)
   v=cs[int(np.argmax(p))][0]; ok+=abs(v-g)<1e-6
  print(json.dumps({'set':name,'n':n,'single':ok,'oracle':orc}))
if __name__=='__main__': main()
