#!/usr/bin/env python3
"""v0.20 规则步骤执行器：训练步骤的上下文->算子，测试按数字顺序执行。"""
import argparse,ast,json,re,sys,collections
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
def op_of(e):
 e=e.body if isinstance(e,ast.Expression) else e
 return OPS.get(type(e.op),'?') if isinstance(e,ast.BinOp) else '?'
def train_rules(p):
 cnt=collections.defaultdict(collections.Counter)
 for l in open(p):
  try: d=json.loads(l)
  except: continue
  for m in re.finditer(r"<<([^>]+)=([^>]+)>>",d['answer']):
   try: e=ast.parse(m.group(1),mode='eval'); o=op_of(e)
   except: continue
   if o=='?': continue
   ctx=d['answer'][:m.start()].replace('\n',' ')
   words=re.findall(r'[a-z]+',ctx.lower())[-5:]
   if words: cnt[' '.join(words)][o]+=1
 return {k:v.most_common(1)[0][0] for k,v in cnt.items() if sum(v.values())>=2}
def apply(a,b,o):
 if o=='+': return a+b
 if o=='-': return a-b
 if o=='*': return a*b
 if o=='/': return a/b if b else None
 return None
def solve(q,rules):
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 if len(ns)<2: return None
 words=re.findall(r'[a-z]+',q.lower()); pos=0; acc=ns[0]; wi=0
 # 对每个后续数字，取它前面 5 个词
 for n in ns[1:]:
  idx=q.find(str(int(n)), pos)
  if idx<0: idx=pos
  before=[w for w in re.findall(r'[a-z]+',q[:idx].lower())][-5:]
  key=' '.join(before); o=rules.get(key)
  if o is None:
   # 退化：根据前文关键词
   s=' '.join(before)
   o='*' if ('each' in s or 'per' in s or 'times' in s) else ('-' if ('left' in s or 'remain' in s) else '+')
  acc=apply(acc,n,o)
  if acc is None: return None
  pos=idx+len(str(int(n)))
 return acc
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rules=train_rules(a.train); ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1
  g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: got=solve(d['question'],rules)
  except Exception: got=None
  if got is not None and abs(float(got)-g)<1e-6: ok+=1
 print(f'{a.test}: {ok}/{n}')
if __name__=='__main__': main()
