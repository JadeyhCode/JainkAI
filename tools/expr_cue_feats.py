#!/usr/bin/env python3
"""v0.16a 从 worked traces 学 cue→算子/常量 的条件概率，作为 rerank 特征。
训练数据：/mnt/models/v19/gsm8k_train_graph.jsonl（只含 train 步骤，不含 dev/locked）。
不学答案，只学 上下文词 → 算子/常量 的分布。"""
import ast,json,math,re,collections,sys

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute',
      'month','year','percent','%','per','each','more','less','left','remain','total',
      'altogether','together','times','share','split','average','difference']

def cue_set(q):
 s=q.lower(); out=set()
 for c in CUES:
  if c=='%':
   if '%' in q: out.add('%')
  elif re.search(r'\b'+re.escape(c)+r'\b',s): out.add(c)
 return out

def _ops(e):
 if isinstance(e,ast.BinOp):
  o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(e.op),'?')
  return _ops(e.left)+_ops(e.right)+[o]
 return []

def _lits(e):
 if isinstance(e,ast.Constant) and isinstance(e.value,(int,float)): return [float(e.value)]
 if isinstance(e,ast.UnaryOp): return _lits(e.operand)
 if isinstance(e,ast.BinOp): return _lits(e.left)+_lits(e.right)
 return []

def train(graph='/mnt/models/v19/gsm8k_train_graph.jsonl'):
 """返回 op_given_cue: cue -> Counter(op), lit_given_cue: cue -> Counter(literal)."""
 op=collections.defaultdict(collections.Counter)
 lit=collections.defaultdict(collections.Counter)
 # qid -> question
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 for l in open(graph):
  try: d=json.loads(l)
  except: continue
  q=qmap.get(d['qid'],'')
  cs=cue_set(q)
  if not cs: continue
  try: e=ast.parse(d['expr'],mode='eval').body
  except Exception: continue
  for o in _ops(e):
   for c in cs: op[c][o]+=1
  # literals in expr that are NOT question numbers (implicit constants)
  qn=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
  for x in _lits(e):
   if not any(abs(x-y)<1e-9 for y in qn):
    for c in cs: lit[c][round(x,6)]+=1
 return op,lit

def prob(counter,key,smooth=1.0):
 tot=sum(counter.values())+smooth*6
 return (counter.get(key,0)+smooth)/tot

class CueModel:
 def __init__(self,op,lit):
  self.op=op; self.lit=lit
 def feats(self,q,e,ns):
  cs=cue_set(q); out=[]
  try: t=ast.parse(e,mode='eval').body
  except Exception: return [0.0]*8
  ops=_ops(t); lits=_lits(t)
  # 算子与 cue 的匹配度
  if cs:
   p=[max(prob(self.op[c],o) for c in cs) for o in ops] if ops else [0.0]
   out.append(sum(math.log(max(x,1e-6)) for x in p))
   out.append(sum(1 for x in p if x>0.5))
   out.append(max(p))
  else:
   out.extend([0.0,0.0,0.0])
  # 隐式常量与 cue 的匹配
  qn=set(round(x,6) for x in ns)
  impl=[x for x in lits if round(x,6) not in qn]
  if cs and impl:
   lp=[]
   for x in impl:
    lp.append(max(prob(self.lit[c],round(x,6)) for c in cs))
   out.append(sum(math.log(max(x,1e-6)) for x in lp))
   out.append(max(lp))
  else:
   out.extend([0.0,0.0])
  out.append(float(len(impl)>0))
  out.append(float(len(cs)>0))
  out.append(float(len(lits)))
  return out

def load_model(graph='/mnt/models/v19/gsm8k_train_graph.jsonl'):
 op,lit=train(graph)
 return CueModel(op,lit)

if __name__=='__main__':
 m=load_model()
 print('cues',len(m.op),'lit cues',len(m.lit))
 for c in ['half','twice','%','dozen','week']:
  print(c, m.op[c].most_common(3), m.lit[c].most_common(3))
