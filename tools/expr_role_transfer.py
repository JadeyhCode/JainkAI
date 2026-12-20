#!/usr/bin/env python3
"""v0.16a 角色映射 procedure transfer：
从 train 相似题取最终表达式，按“数字角色”（price/quantity/rate/remain/whole，来自
link-grammar 依存 links）把 train 数字映射到本题数字，而不是按出现顺序。
纯符号；train 检索 + 角色匹配，locked 只验收。"""
import ast,json,re,sys
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer
from link_dep import strip_pos

PRICE={'cost','costs','paid','pay','pays','price','spent','spend','sells','sold','buy','buys','bought','earns','earn'}
REMAIN={'left','remain','remains','remaining'}
TOTAL={'total','altogether','together'}
RATE={'per','each'}
STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())

def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]

def _val(w):
 b=strip_pos(w).strip('’')
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 return None

def num_roles(clause_links):
 roles={}
 for ls in clause_links:
  adj={}
  for l,k,r in ls:
   adj.setdefault(l,[]).append((k,r)); adj.setdefault(r,[]).append((k,l))
  for w in adj:
   v=_val(w)
   if v is None: continue
   nb=[(k,strip_pos(x).lower()) for k,x in adj[w]]
   names=[x for _,x in nb]
   rs=set()
   if any(x in PRICE for x in names) or any('$'==strip_pos(x) for _,x in nb): rs.add('price')
   if any(x in RATE for x in names): rs.add('rate')
   if any(x in REMAIN for x in names): rs.add('remain')
   if any(x in TOTAL for x in names): rs.add('whole')
   rs.add('quantity')
   roles.setdefault(round(v,6),set()).update(rs)
 return roles

def last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def subst(e,mapping):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return None
 def rec(n):
  if isinstance(n,ast.Constant) and isinstance(n.value,(int,float)):
   return ast.Constant(value=mapping.get(round(float(n.value),6),n.value))
  if isinstance(n,ast.UnaryOp): n.operand=rec(n.operand); return n
  if isinstance(n,ast.BinOp): n.left=rec(n.left); n.right=rec(n.right); return n
  return n
 t=rec(t)
 try: return ast.unparse(t)
 except Exception: return None

class RoleTransfer:
 def __init__(self,links_path='/mnt/models/v16a/train_links.jsonl',k=8):
  self.rows=[]
  for l in open(links_path):
   try: d=json.loads(l)
   except: continue
   e=last_expr(d['answer'])
   if not e: continue
   self.rows.append({'q':d['question'],'e':e,'roles':num_roles(d.get('clause_links',[]))})
  self.vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True)
  self.M=self.vec.fit_transform([r['q'] for r in self.rows])
  self.k=k; self._cache={}
 def candidates(self,q,test_links):
  if q in self._cache: return self._cache[q]
  tr=num_roles(test_links); qn=nums(q)
  v=self.vec.transform([q]); sims=(self.M@v.T).toarray().ravel()
  idx=sims.argsort()[::-1][:self.k]
  out={}
  for i in idx:
   r=self.rows[i]
   lv=leaves(r['e'])
   # 要求 train 表达式的叶子都是题干数字（单步题）
   if not all(any(abs(x-y)<1e-9 for y in nums(r['q'])) for x in lv): continue
   mapping={}; used=set()
   ok=True
   for x in lv:
    role=r['roles'].get(round(x,6),{'quantity'})
    cands=[j for j,y in enumerate(qn) if j not in used and role & tr.get(round(y,6),{'quantity'})]
    if len(cands)!=1: ok=False; break
    j=cands[0]; used.add(j); mapping[round(x,6)]=qn[j]
   if not ok: continue
   ne=subst(r['e'],mapping)
   if not ne: continue
   try: val=float(eval(ne,{'__builtins__':{}},{}))
   except Exception: continue
   out.setdefault(round(val,6),ne)
  self._cache[q]=out
  return out

if __name__=='__main__':
 rt=RoleTransfer()
 rows=[json.loads(l) for l in open('tests/data/gsm8k_holdout200.jsonl')]
 links={json.loads(l)['question']:json.loads(l).get('clause_links',[]) for l in open('/mnt/models/v16a/locked_links.jsonl')}
 hit=0;n=0
 for r in rows:
  q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
  c=rt.candidates(q,links.get(q,[]))
  n+=1; hit+=any(abs(v-g)<1e-6 for v in c)
 print('role transfer oracle',hit,'/',n)
