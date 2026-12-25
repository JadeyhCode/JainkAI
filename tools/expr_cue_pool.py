#!/usr/bin/env python3
"""v0.16a cue 定向常量候选池：
从 train worked traces（gsm8k_train_graph.jsonl）学 每个题干 cue -> 最常见的 (算子, 隐式常量)。
对题干数字 DP 的每个候选值再套这些 (op,const)，只加 4 条/ cue，池子比全常量表小得多。
纯符号；train 学，locked 只验收。"""
import ast,collections,json,re,sys
sys.path.insert(0,'tools')
import expr_dp as dp

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute','month','year','percent','%']
GRAPH='/mnt/models/v19/gsm8k_train_graph.jsonl'
STEPS='/mnt/models/v19/gsm8k_steps_all.jsonl'

def _qmap():
 out={}
 for l in open(STEPS):
  try: d=json.loads(l)
  except: continue
  out[d['qid']]=d['q']
 return out

def _ops(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+[o]
  return []
 return rec(t)

def _lits(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def cues_in(q):
 s=q.lower(); out=[]
 for c in CUES:
  if (c=='%' and '%' in q) or (c!='%' and re.search(r'\b'+re.escape(c)+r'\b',s)): out.append(c)
 return out

def learn(topn=4):
 qmap=_qmap(); cnt=collections.defaultdict(collections.Counter)
 for l in open(GRAPH):
  try: d=json.loads(l)
  except: continue
  q=qmap.get(d['qid'],'').lower()
  if not q: continue
  qn=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  ops=_ops(d['expr'])
  if not ops: continue
  cs=cues_in(q)
  if not cs: continue
  for x in _lits(d['expr']):
   if not any(abs(x-y)<1e-9 for y in qn):
    for c in cs: cnt[c][(ops[-1],round(x,6))]+=1
 return {c:list(v.most_common(topn)) for c,v in cnt.items()}

def apply_ops(v,op,const):
 if op=='+': return v+const
 if op=='-': return v-const
 if op=='*': return v*const
 if op=='/': return v/const if const else None
 return None

def pool(q,max_n=4,top=None):
 ns=dp.numbers(q); a=dp.enum(ns,max_n)
 out=dict(a)
 if top is None: top=learn()
 for c in cues_in(q):
  for (op,const),_n in top.get(c,[]):
   for v,e in list(a.items()):
    nv=apply_ops(v,op,const)
    if nv is None or abs(nv)>1e9: continue
    out.setdefault(round(nv,6), f'({e} {op} {const})')
 return out

if __name__=='__main__':
 top=learn()
 print('cues',len(top))
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0;pools=[]
  for r in rows:
   q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
   if not dp.numbers(q): continue
   n+=1; pl=pool(q,4,top); pools.append(len(pl))
   hit+=any(abs(v-g)<1e-6 for v in pl)
  print(p,'cue pool oracle',hit,'/',n,'avg pool',round(sum(pools)/len(pools)))
