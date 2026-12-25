#!/usr/bin/env python3
"""v0.23 数量角色解析器：局部语境标角色，关系图执行；不查答案。"""
import json,re,sys
ROLE_WORDS={
 'price':['$','cost','costs','price','paid','pay','dollars','cents'],
 'percent':['%','percent','discount','off'],
 'rate':['per','each','hour','day','week','month','mph','km/hr'],
 'whole':['total','altogether','together','sum','all'],
 'remain':['left','remain','remaining','still'],
 'part':['sold','gave','used','eats','bought','spent','lost','ate'],
}
def quantities(q):
 out=[]
 for m in re.finditer(r'\$?(\d[\d,]*(?:\.\d+)?)',q):
  v=float(m.group(1).replace(',','')); a=max(0,m.start()-40); b=min(len(q),m.end()+40)
  ctx=q[a:b].lower(); roles=[]
  for r,ws in ROLE_WORDS.items():
   if any(w in ctx for w in ws): roles.append(r)
  if '$' in q[m.start():m.end()+1]: roles.append('price')
  if '%' in q[m.end():m.end()+2]: roles.append('percent')
  out.append({'v':v,'ctx':ctx,'roles':roles,'pos':m.start()})
 return out
def solve(q):
 s=q.lower(); qs=quantities(q)
 if not qs: return None
 target='cost' if ('cost' in s or 'how much' in s or 'price' in s) else ('count' if 'how many' in s else 'number')
 price=[x for x in qs if 'price' in x['roles']]
 pct=[x for x in qs if 'percent' in x['roles']]
 rate=[x for x in qs if 'rate' in x['roles']]
 whole=[x for x in qs if 'whole' in x['roles']]
 # 折扣/百分比
 if pct and target=='cost' and len(qs)>=2:
  base=price[0]['v'] if price else qs[0]['v']; return base*(1-pct[0]['v']/100) if pct[0]['v']<=1 else base*(1-pct[0]['v']/100)
 # 单价 * 数量/份数
 if price and target=='cost':
  count=[x for x in qs if x not in price]
  if count: return price[0]['v']*count[0]['v']
 # 速率 * 时长/份数
 if rate and len(qs)>=2:
  return rate[0]['v']*qs[0]['v']
 # 整体 - 部分
 if whole and len(qs)>=2:
  return qs[0]['v']-sum(x['v'] for x in qs[1:])
 # 剩余
 if 'remain' in s and len(qs)>=2:
  return qs[0]['v']-sum(x['v'] for x in qs[1:])
 # 比较
 if ('more than' in s or 'difference' in s) and len(qs)>=2:
  return abs(qs[0]['v']-qs[1]['v'])
 return None
if __name__=='__main__':
 p=sys.argv[1]; rows=[json.loads(l) for l in open(p) if l.strip()]; ok=0
 for d in rows:
  g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',','')); v=solve(d['question'])
  if v is not None and abs(float(v)-g)<1e-6: ok+=1
 print(p,ok,'/',len(rows))
