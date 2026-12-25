#!/usr/bin/env python3
"""v0.16a Link Grammar 语义 v2：用缓存树，抽数量/单位/角色/关系候选；dev 调，locked 只验收。"""
import json,re,sys,ast
NUMW={'one':1,'two':2,'three':3,'four':4,'five':5,'six':6,'seven':7,'eight':8,'nine':9,'ten':10,'eleven':11,'twelve':12,'thirteen':13,'fourteen':14,'fifteen':15,'sixteen':16,'seventeen':17,'eighteen':18,'nineteen':19,'twenty':20,'thirty':30,'forty':40,'fifty':50,'sixty':60,'hundred':100,'thousand':1000}
def sexpr(s):
 toks=re.findall(r'\(|\)|[^\s()]+',s); pos=0
 def rec():
  nonlocal pos
  if pos>=len(toks): return []
  if toks[pos]=='(':
   pos+=1; tag=toks[pos] if pos<len(toks) else ''; pos+=1; kids=[]
   while pos<len(toks) and toks[pos]!=')': kids.append(rec())
   pos+=1; return [tag]+kids
  t=toks[pos]; pos+=1; return t
 return rec()
def leaf_words(n):
 if isinstance(n,str): return [n]
 out=[]
 for x in n[1:]: out+=leaf_words(x)
 return out
def base(w): return re.split(r'[.\\]',w)[0]
def val_of(w):
 b=base(w)
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',b): return float(b.replace(',',''))
 if b.lower() in NUMW: return float(NUMW[b.lower()])
 return None
def nums(n):
 out=[]
 for w in leaf_words(n):
  v=val_of(w)
  if v is not None: out.append(v)
 return out
def text(n):
 return ' '.join(base(w) for w in leaf_words(n) if not re.match(r'^[{}().]+$',w))
def has_word(n,w):
 return any(base(x).lower()==w for x in leaf_words(n))
def extract(trees):
 frames=[]
 for t in trees:
  tr=sexpr(t)
  def walk(n):
   if not isinstance(n,list): return
   tag=n[0]
   if tag=='NP':
    vs=nums(n); txt=text(n).lower()
    if vs:
     role='quantity'
     if '$' in txt or 'dollar' in txt or 'cost' in txt or 'price' in txt or 'paid' in txt: role='price'
     for v in vs: frames.append({'v':v,'role':role,'np':txt,'unit':unit_of(txt)})
    return
   if tag=='PP':
    txt=text(n).lower(); vs=nums(n)
    rate='per' in txt or 'each' in txt
    if vs:
     for v in vs: frames.append({'v':v,'role':'rate' if rate else 'quantity','np':txt,'unit':unit_of(txt)})
    return
   for c in n[1:]: walk(c)
  walk(tr)
 return frames
UNITS=['dollar','dollars','cent','cents','egg','eggs','hour','hours','minute','minutes','day','days','week','weeks','mile','miles','apple','apples','cookie','cookies','student','students','person','people','ticket','tickets','book','books','pen','pens','pencil','pencils','pound','pounds','liter','liters','percent']
def unit_of(txt):
 for u in UNITS:
  if re.search(r'\b'+u+r'\b',txt): return u
 return 'unknown'
def target(q):
 s=q.lower()
 if 'how many' in s: return 'count'
 if 'how much' in s or 'cost' in s or 'price' in s or '$' in q: return 'cost'
 return 'value'
def candidates(q,frames):
 vs=[f['v'] for f in frames]
 if len(vs)<2: return {}
 out={'sum':sum(vs),'first':vs[0],'last':vs[-1],'prod':vs[0]*vs[1],'diff':abs(vs[0]-vs[1])}
 if vs[1]: out['ratio']=vs[0]/vs[1]
 if len(vs)>=3: out['whole_part']=vs[0]-sum(vs[1:])
 prices=[f for f in frames if f['role']=='price']; rates=[f for f in frames if f['role']=='rate']
 if prices:
  others=[f['v'] for f in frames if f['role']!='price']
  if others: out['price_count']=prices[0]['v']*others[0]
  if len(others)>=2: out['price_remain']=prices[0]['v']*(others[0]-sum(others[1:]))
 if rates:
  others=[f['v'] for f in frames if f['role']!='rate']
  if others: out['rate_time']=rates[0]['v']*others[0]
 return out
def solve(q,trees):
 fr=extract(trees); c=candidates(q,fr); s=q.lower(); t=target(q)
 if not c: return None
 # 规则优先级（可解释）
 if 'price_remain' in c and ('remainder' in s or 'remain' in s or 'left' in s or 'sells' in s): return c['price_remain']
 if 'price_count' in c and t=='cost': return c['price_count']
 if 'rate_time' in c and ('per' in s or 'each' in s): return c['rate_time']
 if 'whole_part' in c and ('left' in s or 'remain' in s): return c['whole_part']
 if 'sum' in c and ('total' in s or 'together' in s or 'altogether' in s): return c['sum']
 if 'prod' in c and ('each' in s or 'times' in s): return c['prod']
 if 'diff' in c and ('more than' in s or 'difference' in s): return c['diff']
 return None
def run(cache):
 ok=0;n=0
 for l in open(cache):
  d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=solve(d['question'],d['trees'])
  except Exception: v=None
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(cache,ok,'/',n)
if __name__=='__main__':
 for p in sys.argv[1:]: run(p)
