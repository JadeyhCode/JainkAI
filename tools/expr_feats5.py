#!/usr/bin/env python3
"""v0.16a 特征集5：feats2 + 学到的步骤模板匹配（从 train 步骤学表达式骨架，不看答案）。
骨架 = 表达式树形状（算子序列+叶数），对题干 cue 的条件概率。"""
import ast,json,math,re,sys,collections
sys.path.insert(0,'tools')
import expr_feats2 as f2

SKEL_CACHE=None

def _shape(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant): return 'N'
  if isinstance(n,ast.UnaryOp): return 'u'+rec(n.operand)
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return '('+rec(n.left)+o+rec(n.right)+')'
  return '?'
 return rec(t)

def _opseq(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return ''
 def rec(n):
  if isinstance(n,ast.BinOp):
   o={ast.Add:'+',ast.Sub:'-',ast.Mult:'*',ast.Div:'/'}.get(type(n.op),'?')
   return rec(n.left)+rec(n.right)+o
  return ''
 return rec(t)

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute','month','year','percent','%','per','each','more','less','left','remain','total','altogether','together','times','share','split','average','difference']

def cue_set(q):
 s=q.lower(); out=set()
 for c in CUES:
  if c=='%':
   if '%' in q: out.add('%')
  elif re.search(r'\b'+re.escape(c)+r'\b',s): out.add(c)
 return out

def train(graph='/mnt/models/v19/gsm8k_train_graph.jsonl'):
 qmap={}
 for l in open('/mnt/models/v19/gsm8k_steps_all.jsonl'):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 cnt=collections.defaultdict(collections.Counter)
 for l in open(graph):
  try: d=json.loads(l)
  except: continue
  q=qmap.get(d['qid'],'')
  sh=_shape(d['expr'])
  if not sh: continue
  for c in cue_set(q): cnt[c][sh]+=1
 return cnt

class ShapeModel:
 def __init__(self,cnt): self.cnt=cnt
 def feats(self,q,e):
  cs=cue_set(q); sh=_shape(e)
  if not sh: return [0.0]*4
  if not cs: return [0.0,0.0,0.0,float(sh.count('('))]
  # 该形状在 cue 条件下的概率（平滑）
  best=0.0; tot=0
  for c in cs:
   d=self.cnt[c]; n=sum(d.values())+1
   p=(d.get(sh,0)+0.5)/n
   best=max(best,p); tot+=p
  return [best,tot/len(cs),math.log(best+1e-9),float(sh.count('('))]

def load_model(graph='/mnt/models/v19/gsm8k_train_graph.jsonl'):
 return ShapeModel(train(graph))

def feats5(q,v,e,n,model=None):
 out=list(f2.feats2(q,v,e,n))
 if model is None:
  global _M
  try:
   _M=_M if '_M' in globals() else load_model()
  except Exception:
   _M=None
  model=_M
 out.extend(model.feats(q,e) if model else [0.0]*4)
 return out

if __name__=='__main__':
 m=load_model()
 print('cues',len(m.cnt))
