#!/usr/bin/env python3
"""v0.16a 从 worked traces 学“哪些题干数字进入最终答案”。
训练：train 答案最后一个 <<expr=result>> 的表达式，其叶子数字即最终用到的数字。
特征只用题干（位置/量级/单位/上下文词）；输出每个数字被使用的概率。
纯符号特征 + 逻辑回归；不碰 locked。"""
import ast,json,re,sys,numpy as np
sys.path.insert(0,'tools')
import expr_units as eu
from sklearn.linear_model import LogisticRegression
from sklearn.preprocessing import StandardScaler

CUES=['half','twice','double','third','quarter','dozen','pair','week','hour','minute',
 'month','year','percent','%','per','each','more','less','left','remain','total',
 'altogether','together','times','share','split','average','difference','cost','price',
 'paid','spent','sold','bought','gave','used','remaining','how many','how much']

def _last_expr(answer):
 ms=re.findall(r'<<([^>]+)=[^>]+>>',answer)
 return ms[-1] if ms else None

def _leaves(e):
 try: t=ast.parse(e,mode='eval').body
 except Exception: return []
 def rec(n):
  if isinstance(n,ast.Constant): return [float(n.value)]
  if isinstance(n,ast.UnaryOp): return rec(n.operand)
  if isinstance(n,ast.BinOp): return rec(n.left)+rec(n.right)
  return []
 return rec(t)

def used_numbers(q,answer):
 """返回题干数字里被最终表达式用到的下标集合。"""
 e=_last_expr(answer)
 if not e: return set()
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 lv=_leaves(e); used=set()
 for x in lv:
  for i,y in enumerate(ns):
   if abs(x-y)<1e-9: used.add(i); break
 return used

def num_feats(q):
 """每个题干数字一组特征。"""
 toks=re.findall(r"[A-Za-z]+|\d[\d,]*(?:\.\d+)?|\$|%",q)
 ns=[float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
 nu=eu.num_units(q)
 unit_by_i={}
 for v,u,pos in nu: unit_by_i[pos]=u
 out=[]; low=q.lower(); maxv=max(ns) if ns else 0; minv=min(ns) if ns else 0
 for idx in range(len(ns)):
  v=ns[idx]
  # token position
  tpos=[i for i,t in enumerate(toks) if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',t) and abs(float(t.replace(',',''))-v)<1e-9]
  tp=tpos[0] if tpos else 0
  pre=toks[max(0,tp-1)].lower() if tp>0 else ''
  nxt=toks[tp+1].lower() if tp+1<len(toks) else ''
  nxt2=toks[tp+2].lower() if tp+2<len(toks) else ''
  win=[w.lower() for w in toks[max(0,tp-4):tp+5]]
  unit=unit_by_i.get(idx,'?')
  out.append([
   idx, len(ns), idx/max(1,len(ns)-1) if len(ns)>1 else 0.0,
   v, np.log1p(abs(v)), float(v==int(v)), float(v<0), float(v==maxv), float(v==minv),
   float(v==0), float(v==1), float(v==100), float(v==0.5), float(v==2), float(v==3),
   float(pre=='$'), float(nxt=='%'), float(pre=='each'), float(pre=='per'),
   float(nxt in ('each','per')), float('each' in win), float('per' in win),
   float(unit!='?'), float(unit=='dollars'), float(unit=='percent'),
   float(unit in ('hour','minute','day','week','month','year')),
   *[1.0 if c in low else 0.0 for c in CUES],
  ])
 return ns,out

def train(path='/mnt/models/v16a/train6000_clean.jsonl'):
 X=[];Y=[]
 for l in open(path):
  try: d=json.loads(l)
  except: continue
  q=d['question']; a=d['answer']
  used=used_numbers(q,a)
  ns,fs=num_feats(q)
  if not ns: continue
  for i,f in enumerate(fs):
   X.append(f); Y.append(1 if i in used else 0)
 X=np.array(X);Y=np.array(Y)
 sc=StandardScaler().fit(X)
 m=LogisticRegression(C=1.0,max_iter=1000).fit(sc.transform(X),Y)
 return m,sc

class UsageModel:
 def __init__(self,m,sc): self.m=m; self.sc=sc; self._cache={}
 def probs(self,q):
  if q in self._cache: return self._cache[q]
  ns,fs=num_feats(q)
  if not ns:
   out=([],np.array([])); self._cache[q]=out; return out
  P=self.m.predict_proba(self.sc.transform(np.array(fs)))[:,1]
  out=(ns,P); self._cache[q]=out
  return out
 def feats(self,q,e,ns):
  """候选表达式的使用概率特征：叶子数字的 log p 和/极小值/未使用计数。"""
  ns2,P=self.probs(q)
  if len(ns2)==0: return [0.0]*6
  lv=_leaves(e)
  ps=[]; unmatched=0
  for x in lv:
   hit=[P[i] for i,y in enumerate(ns2) if abs(x-y)<1e-9]
   if hit: ps.append(float(hit[0]))
   else: unmatched+=1
  if not ps: return [0.0,0.0,0.0,float(unmatched),0.0,0.0]
  lp=float(np.sum(np.log(np.clip(ps,1e-6,1.0))))
  # 覆盖全部题干数字的奖励（按预测使用概率）
  used_prob=float(np.sum(P))
  return [lp, float(np.min(ps)), float(np.mean(ps)), float(unmatched),
          float(len(ps)), used_prob-float(len(ps))]

if __name__=='__main__':
 m,sc=train()
 um=UsageModel(m,sc)
 for p in sys.argv[1:]:
  ok=0;n=0
  for l in open(p):
   d=json.loads(l); q=d['question']; a=d['answer']
   ns,P=um.probs(q)
   if not ns: continue
   n+=1
   used=used_numbers(q,a)
   pred=set(np.argsort(-P)[:max(1,len(used))].tolist())
   ok+=pred==used
  print(p,'exact-usage',ok,'/',n)
