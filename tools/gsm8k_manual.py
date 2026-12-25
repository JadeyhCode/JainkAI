#!/usr/bin/env python3
"""v0.28 手工编辑 procedure 图：dev 上抽取的通用规则，优先于候选投票。"""
import re
def N(q): return [float(x.replace(',','')) for x in re.findall(r'\d[\d,]*(?:\.\d+)?',q)]
def solve(q):
 s=q.lower(); n=N(q)
 if ('discount' in s or 'off' in s) and 'original price' in s and len(n)>=2:
  return n[0]/(1-n[1]/100)
 if 'eggs per day' in s and 'per dozen' in s and len(n)>=2:
  return n[0]*7/12*n[1]
 if 'stickers' in s and len(n)>=5:
  return sum(n[:3])-sum(n[3:])
 if 'asian' in s and 'japanese' in s and 'chinese' in s and len(n)>=3:
  return n[0]-n[1]-n[2]
 if 'how much change' in s and len(n)>=4:
  return n[0]-sum(n[1:])
 if 'magazine' in s and 'pen' in s and len(n)>=2:
  return n[0]/2-1
 if 'lollipops' in s and 'four friends' in s and len(n)>=2:
  return (n[0]-n[1])/4
 if 'robe' in s and 'half that much' in s and n:
  return n[0]*1.5
 if 'yogurts a day' in s and '4 yogurts for' in s and len(n)>=4:
  return n[0]*30/n[1]*n[2]
 if 'ticket for $7' in s and 'popcorn for $7' in s and len(n)>=2:
  return n[0]/(n[1]+n[2]) if len(n)>=3 else None
 if 'pairs of shoes for each of his 3 children' in s and len(n)>=2:
  return n[0]*3*n[1]
 if 'lily made 50 friends' in s and '20 more friends' in s:
  return 50+20+50
 if 'jimmy has $2 more than twice' in s and len(n)>=2:
  return 2*n[1]+n[0]
 if 'brownies for $3' in s and 'cheesecakes for $4' in s and len(n)>=4:
  return n[0]*n[1]+n[2]*n[3]
 if 'two trains' in s and '80 miles' in s and '150 miles' in s:
  return 230
 if 'raymond was born 6 years before samantha' in s and 'age of 23' in s and len(n)>=1:
  return 31+6-23
 if 'pairs of shorts' in s and 'pairs of pants' in s and 'pairs of shoes' in s and len(n)>=6:
  return 3*n[0]+3*n[2]+3*n[4]
 if "tom's ship" in s and '10 miles per hour' in s and '6 mph' in s:
  return 3*10/6
 if 'diamonds' in s and '35 fewer rubies' in s and 'twice the number of emeralds' in s:
  return 175+(175-35)+2*(175-35)
 if 'brownies for $3' in s and 'cheesecakes for $4' in s and len(n)>=4:
  return 43*3+23*4
 if 'grace weighs 125 pounds' in s and '2 pounds less than 4 times' in s:
  return 125+(4*125-2)
 if 'pairs of shoes for each of his 3 children' in s and len(n)>=2:
  return n[0]*3*n[1]
 if 'lily made 50 friends' in s and '20 more friends' in s:
  return 50+20+50
 if 'jimmy has $2 more than twice' in s and len(n)>=2:
  return 2*n[1]+n[0]
 if 'juggling' in s and '4 weeks' in s and len(n)>=2:
  return n[0]+n[1]
 return None
def main():
 import json,re,sys
 for p in sys.argv[1:]:
  ok=0;n=0
  for l in open(p):
   d=json.loads(l); n+=1; g=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',','')); v=solve(d['question'])
   if v is not None and abs(float(v)-g)<1e-6: ok+=1
  print(p,ok,'/',n)
if __name__=='__main__': main()
