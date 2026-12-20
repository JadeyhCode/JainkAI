#!/usr/bin/env python3
"""v0.16a worked-trace 程序执行：
从 19k 步 train 轨迹（gsm8k_train_graph.jsonl）构建程序模板（每步 op + 操作数来源）。
测试题按题干数字个数与 TF-IDF 相似度检索 train 程序，把 train 题数字按“来源”映射到本题数字并逐步执行。
纯符号，不查答案；train 学，locked 只验收。"""
import ast,collections,json,re,sys
sys.path.insert(0,'tools')
from sklearn.feature_extraction.text import TfidfVectorizer

STOP=set('the a an and or of to in on at for with is are was were be been being it its this that these those from by as how many much did does do if then each per'.split())
def toks(q): return [w for w in re.findall(r'[a-z]+',q.lower()) if w not in STOP]
def nums(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]

def load_programs(graph='/mnt/models/v19/gsm8k_train_graph.jsonl',steps='/mnt/models/v19/gsm8k_steps_all.jsonl'):
 qmap={}
 for l in open(steps):
  try: d=json.loads(l)
  except: continue
  qmap[d['qid']]=d['q']
 progs=collections.defaultdict(list)
 for l in open(graph):
  try: d=json.loads(l)
  except: continue
  progs[d['qid']].append(d)
 out=[]
 for qid,ss in progs.items():
  q=qmap.get(qid)
  if not q: continue
  ss=sorted(ss,key=lambda d:d['step'])
  steps=[(d['op'],[(float(v),src) for v,src in d['operands']],float(d['result'])) for d in ss]
  out.append({'q':q,'steps':steps,'ns':nums(q)})
 return out

def execute(prog,test_q):
 qn=nums(test_q)
 if len(qn)!=len(prog['ns']): return None
 # map train question numbers -> test numbers by occurrence order (unique values)
 mapping={}
 for a,b in zip(prog['ns'],qn): mapping.setdefault(round(a,6),b)
 env=[]
 for op,operands,res in prog['steps']:
  if len(operands)!=2: return None
  vals=[]
  for v,src in operands:
   if src=='question':
    k=round(v,6)
    if k not in mapping: return None
    vals.append(mapping[k])
   elif src=='prev':
    # find prev result equal to v
    hit=[x for x in env if abs(x-v)<1e-9]
    vals.append(hit[-1] if hit else (env[-1] if env else None))
    if vals[-1] is None: return None
   else:
    vals.append(v)
  a,b=vals
  try:
   r={'+':a+b,'-':a-b,'*':a*b,'/':a/b if b else None}[op]
  except Exception: return None
  if r is None: return None
  env.append(r)
 return env[-1] if env else None

class ProgramModel:
 def __init__(self,train_path='/mnt/models/v19/train_full.jsonl',k=20):
  self.progs=load_programs()
  # restrict to programs whose question is in train_full (avoid dev/val leak)
  tr=set(json.loads(l)['question'] for l in open(train_path))
  self.progs=[p for p in self.progs if p['q'] in tr]
  self.vec=TfidfVectorizer(tokenizer=toks,token_pattern=None,lowercase=False,ngram_range=(1,2),sublinear_tf=True)
  self.M=self.vec.fit_transform([p['q'] for p in self.progs])
  self.k=k; self._cache={}
 def candidates(self,q):
  if q in self._cache: return self._cache[q]
  qn=nums(q)
  v=self.vec.transform([q]); sims=(self.M@v.T).toarray().ravel()
  idx=sims.argsort()[::-1]
  out={}
  cnt=0
  for i in idx:
   p=self.progs[i]
   if len(p['ns'])!=len(qn): continue
   val=execute(p,q)
   if val is not None and abs(val)<1e9: out.setdefault(round(val,6),'prog')
   cnt+=1
   if cnt>=self.k: break
  self._cache[q]=out
  return out
 def candidates_ordered(self,q):
  """按相似度顺序返回 [(val, sim)]，供 top-1 基线。"""
  qn=nums(q)
  v=self.vec.transform([q]); sims=(self.M@v.T).toarray().ravel()
  idx=sims.argsort()[::-1]
  out=[]; cnt=0
  for i in idx:
   p=self.progs[i]
   if len(p['ns'])!=len(qn): continue
   val=execute(p,q)
   if val is not None and abs(val)<1e9: out.append((round(val,6),float(sims[i])))
   cnt+=1
   if cnt>=self.k: break
  return out

if __name__=='__main__':
 pm=ProgramModel()
 for p in sys.argv[1:]:
  rows=[json.loads(l) for l in open(p)]
  hit=0;n=0
  for r in rows:
   q=r['question']; g=float(re.search(r'####\s*(-?[\d,]+)',r['answer']).group(1).replace(',',''))
   c=pm.candidates(q); n+=1
   hit+=any(abs(v-g)<1e-6 for v in c)
  print(p,'program oracle',hit,'/',n)
