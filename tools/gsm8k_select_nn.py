#!/usr/bin/env python3
"""v0.20 1-NN selector：在 dev 上学“相似题哪个执行器正确”，测试用邻居投票。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
STOP=set("a an the of to in on for and or is are was were be with at by from as that this it its he she they".split())
def toks(q): return {w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP and len(w)>1}
def methods(q,rows,rules): return {'g':g.solve(q),'r':r.solve(q,rules),'c':c.solve(q,rows)}
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--dev',default='tests/data/gsm8k_dev200.jsonl'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train); dev=[]
 for l in open(a.dev):
  d=json.loads(l); gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  vals=methods(d['question'],rows,rules); good={k:(v is not None and abs(float(v)-gold)<1e-6) for k,v in vals.items()}
  dev.append((toks(d['question']),good))
 ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  qt=toks(d['question']); vals=methods(d['question'],rows,rules)
  best=sorted(dev,key=lambda x:-len(qt&x[0])/max(1,len(qt|x[0])))[:5]
  score={'g':0,'r':0,'c':0}
  for dt,good in best:
   sim=len(qt&dt)/max(1,len(qt|dt))
   for k,v in good.items():
    if v: score[k]+=sim
  choice=max(score,key=score.get) if any(score.values()) else 'r'
  v=vals[choice]
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(f'{a.test}: {ok}/{n}')
if __name__=='__main__': main()
