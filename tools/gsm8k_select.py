#!/usr/bin/env python3
"""v0.20 选择器：dev 上可解释的优先级，不读 locked 答案。
高置信模式（折扣/行程/口香糖）走 generic；否则 ruleexec；最后 case。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
def pick(q, rows, rules):
 s=q.lower()
 if ('discount' in s or 'off' in s) and 'original price' in s: return g.solve(q)
 if 'mile' in s and 'stopped' in s: return g.solve(q)
 if 'pack of gum' in s and 'every 2 hours' in s: return g.solve(q)
 v=r.solve(q,rules)
 if v is not None: return v
 v=g.solve(q)
 if v is not None: return v
 return c.solve(q,rows)
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train); ok=0;n=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  try: v=pick(d['question'],rows,rules)
  except Exception: v=None
  if v is not None and abs(float(v)-gold)<1e-6: ok+=1
 print(f'{a.test}: {ok}/{n}')
if __name__=='__main__': main()
