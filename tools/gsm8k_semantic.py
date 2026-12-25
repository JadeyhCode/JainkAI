#!/usr/bin/env python3
"""v0.30 符号语义内核原型：
- 数量/单位/角色 parser
- 关系执行（price*count, rate*time, whole-part, sum, percent, diff）
- 从 train steps 学关系权重
- 不用 locked 调参
"""
import ast,json,re,sys,math,collections
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
UNITS=['dollars','dollar','cents','cent','eggs','egg','cookies','cookie','hours','hour','minutes','minute','days','day','weeks','week','miles','mile','meters','feet','pounds','pound','kg','liters','liter','apples','apple','students','student','people','tickets','ticket','books','book','pens','pen','pencils','pencil','percent','%']
ROLE_WORDS={
 'price':['$','cost','costs','price','paid','pay','dollars','cents','each'],
 'percent':['%','percent','discount','off'],
 'rate':['per','each','hour','day','week','month','mph','km/hr','speed'],
 'whole':['total','altogether','together','sum','all'],
 'remain':['left','remain','remaining','still','rest'],
 'part':['sold','gave','used','eats','bought','spent','lost','ate'],
}
def numbers(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def units(q):
 s=q.lower(); out=[]
 for u in UNITS:
  if re.search(r'\b'+re.escape(u)+r'\b',s): out.append(u.rstrip('s'))
 return out
def target(q):
 s=q.lower()
 if '$' in q or 'cost' in s or 'how much' in s: return 'cost'
 if '%' in q or 'percent' in s: return 'percent'
 if 'how many' in s: return 'count'
 return 'number'
def parse(q):
 ns=numbers(q); out=[]
 for i,n in enumerate(ns):
  # 局部 40 字符窗口
  m=re.search(re.escape(str(int(n))) if n==int(n) else re.escape(str(n)),q)
  if not m: continue
  a=max(0,m.start()-50); b=min(len(q),m.end()+50); ctx=q[a:b].lower()
  roles=[r for r,ws in ROLE_WORDS.items() if any(w in ctx for w in ws)]
  out.append((n,roles,ctx))
 return out
def op_of(e):
 e=e.body if isinstance(e,ast.Expression) else e
 return OPS.get(type(e.op),'?') if isinstance(e,ast.BinOp) else '?'
def train_weights(steps='/mnt/models/v19/gsm8k_train_steps.jsonl'):
 # 关系名 <- 算子 + 上下文关键词
 cnt=collections.Counter()
 for l in open(steps):
  d=json.loads(l); s=re.search(r'<<([^>]+)=',d['q'] if False else '')
  # steps 文件有 expr/ctx
  try: o=op_of(ast.parse(d['expr'],mode='eval'))
  except Exception: continue
  ctx=d.get('ctx','').lower(); words=set(re.findall(r'[a-z]+',ctx))
  for w in words: cnt[(o,w)]+=1
 return cnt
def relation_candidates(q):
 ns=numbers(q); p=parse(q); t=target(q); sc=[]
 def add(name,val):
  if val is not None and math.isfinite(val): sc.append((name,val))
 if len(ns)>=2:
  add('sum',sum(ns)); add('diff',abs(ns[0]-ns[1])); add('prod',ns[0]*ns[1])
  if ns[1]: add('ratio',ns[0]/ns[1])
 if len(ns)>=3:
  add('whole_part',ns[0]-sum(ns[1:])); add('two_step',(ns[0]+ns[1])*ns[2])
 # 角色关系
 price=[x for x in p if 'price' in x[1]]; cnt=[x for x in p if 'part' in x[1] or 'rate' in x[1]]
 if price and cnt: add('price_count',price[0][0]*cnt[0][0])
 rate=[x for x in p if 'rate' in x[1]]
 if rate and len(ns)>=2: add('rate_time',rate[0][0]*ns[0])
 whole=[x for x in p if 'whole' in x[1]]
 if whole: add('whole_sum',sum(ns))
 if t=='cost': add('cost_sum',sum(ns))
 return sc
_W_CACHE=None
def solve(q,weights):
 global _W_CACHE
 if weights is None:
  if _W_CACHE is None: _W_CACHE=train_weights()
  weights=_W_CACHE
 sc=relation_candidates(q)
 if not sc: return None
 # 用上下文词给关系打分：关系名对应算子/关键词
 ctx=set(re.findall(r'[a-z]+',q.lower())); best=None
 for name,v in sc:
  score=0.0
  # 关系先验
  if name in ('price_count','cost_sum') and target(q)=='cost': score+=2
  if name=='whole_part' and ('left' in ctx or 'remain' in ctx): score+=3
  if name=='sum' and ('total' in ctx or 'together' in ctx): score+=2
  if name=='prod' and ('each' in ctx or 'per' in ctx): score+=2
  if name=='rate_time' and ('hour' in ctx or 'per' in ctx): score+=2
  if best is None or score>best[0]: best=(score,name,v)
 return best[2] if best else None
def main():
 test=sys.argv[1]; weights=train_weights(); ok=0;n=0
 for l in open(test):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],weights)
  except Exception: v=None
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(f'{test}: {ok}/{n}')
if __name__=='__main__': main()
