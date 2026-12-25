#!/usr/bin/env python3
"""v0.16a ILP 原型：从 19k worked traces 学 (context word -> operator) 规则；
在 dev 调规则，locked 验收；不是神经网络。"""
import ast,json,re,sys,collections
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
def op(e):
 e=e.body if isinstance(e,ast.Expression) else e
 return OPS.get(type(e.op),'?') if isinstance(e,ast.BinOp) else '?'
def learn(steps='/mnt/models/v19/gsm8k_train_steps.jsonl',min_support=3,min_conf=0.55):
 cnt=collections.defaultdict(collections.Counter)
 for l in open(steps):
  try: d=json.loads(l); o=op(ast.parse(d['expr'],mode='eval')); ctx=d.get('ctx','')
  except Exception: continue
  if o=='?': continue
  for w in set(re.findall(r'[a-z]+',ctx.lower())): cnt[w][o]+=1
 rules={}
 for w,c in cnt.items():
  tot=sum(c.values()); o,n=c.most_common(1)[0]
  if n>=min_support and n/tot>=min_conf: rules[w]=(o,n/tot)
 return rules
def choose(ctx,rules):
 score=collections.Counter()
 for w in re.findall(r'[a-z]+',ctx.lower()):
  if w in rules: o,conf=rules[w]; score[o]+=conf
 return score.most_common(1)[0][0] if score else None
def main():
 test=sys.argv[1]; rules=learn(); ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',d['question'])]
  if len(ns)<2: continue
  acc=ns[0]
  for i in range(1,len(ns)):
   # 取当前数字前的 8 个词作为上下文
   pos=d['question'].find(str(int(ns[i]))) if ns[i]==int(ns[i]) else d['question'].find(str(ns[i]))
   ctx=d['question'][:pos] if pos>0 else d['question']
   o=choose(ctx,rules) or '+'
   acc={'+':acc+ns[i],'-':acc-ns[i],'*':acc*ns[i],'/':acc/ns[i] if ns[i] else 0}[o]
  if abs(acc-g)<1e-6: ok+=1
 print(f'{test}: {ok}/{n} rules={len(rules)}')
if __name__=='__main__': main()
