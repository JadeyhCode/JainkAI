#!/usr/bin/env python3
"""v0.16a 结构化 ILP：从 train steps 学 (role_a, role_b)->operator。
只学算子，不学答案；limited to parsed quantities."""
import ast,json,re,sys,collections
sys.path.insert(0,'tools')
import dep_grammar as dg
OPS={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}
def op_of(expr):
 e=ast.parse(expr,mode='eval').body
 if isinstance(e,ast.BinOp): return OPS.get(type(e.op),'?')
 return '?'
def learn(path='/mnt/models/v19/gsm8k_train_steps.jsonl'):
 cnt=collections.defaultdict(collections.Counter)
 for l in open(path):
  try: d=json.loads(l); expr=d['expr']; q=d['q']
  except: continue
  o=op_of(expr)
  if o=='?': continue
  qs=dg.quantities(q)
  if len(qs)<2: continue
  # 用表达式里前两个常量映射数量角色（同值优先）
  nums=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',expr)]
  roles=[]
  for v in nums[:2]:
   hit=[x['role'] for x in qs if abs(x['value']-v)<1e-9]
   if hit: roles.append(hit[0])
   else: roles.append('literal')
  if len(roles)>=2: cnt[tuple(roles)][o]+=1
 return {k:v.most_common(1)[0][0] for k,v in cnt.items() if sum(v.values())>=2}
def execute(q,rules):
 qs=dg.quantities(q)
 if len(qs)<2: return None
 vals=[x['value'] for x in qs]; rs=[x['role'] for x in qs]
 # 常见角色对优先，再按顺序
 for i in range(len(qs)):
  for j in range(i+1,len(qs)):
   key=(rs[i],rs[j])
   if key in rules:
    o=rules[key]
    a,b=vals[i],vals[j]
    return {'+':a+b,'-':a-b,'*':a*b,'/':a/b if b else 0}[o]
 return None
if __name__=='__main__':
 rules=learn()
 for p in sys.argv[1:]:
  ok=0;n=0
  for l in open(p):
   d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
   try: v=execute(d['question'],rules)
   except Exception: v=None
   if v is not None and abs(float(v)-g)<1e-6: ok+=1
  print(p,ok,'/',n,'rules',len(rules))
