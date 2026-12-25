#!/usr/bin/env python3
"""v0.21 题型邻居选择器：train 上记录每个候选方法是否正确；
测试取相似题邻居，按相似度投票选方法。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_ruleexec as r, gsm8k_bag as bag
STOP=set("a an the of to in on for and or is are was were be with at by from as that this it its he she they his her their".split())
def toks(q): return {w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP and len(w)>1}
def load(p):
 out=[]
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  m=re.search(r'####\s*(-?[\d,]+)',d['answer'])
  if m: out.append((d['question'],float(m.group(1).replace(',',''))))
 return out
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); ap.add_argument('--top',type=int,default=20); a=ap.parse_args()
 rules=r.train_rules(a.train); tr=[]
 for q,g in load(a.train):
  vals=bag.cands(q,[],rules); good={k:(abs(float(v)-g)<1e-6) for k,v in vals.items()}
  tr.append((toks(q),good))
 ok=0;n=0;oracle=0
 for q,gold in load(a.test):
  n+=1; vals=bag.cands(q,[],rules)
  oracle+=any(abs(float(v)-gold)<1e-6 for v in vals.values())
  qt=toks(q); best=sorted(tr,key=lambda x:-len(qt&x[0])/max(1,len(qt|x[0])))[:a.top]
  score={}
  for dt,good in best:
   sim=len(qt&dt)/max(1,len(qt|dt))
   for k,v in good.items():
    if v: score[k]=score.get(k,0)+sim
  choice=max(score,key=score.get) if score else None
  if choice in vals and abs(float(vals[choice])-gold)<1e-6: ok+=1
 print(json.dumps({'n':n,'single':ok,'oracle':oracle},ensure_ascii=False))
if __name__=='__main__': main()
