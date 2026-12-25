#!/usr/bin/env python3
"""v0.20 三执行器对照：generic / ruleexec / case。
报 single（规则执行器）、oracle@3（任一答对，非可部署）与 selector（无答案选择）。"""
import argparse,json,re,sys
sys.path.insert(0,'tools')
import gsm8k_generic as g, gsm8k_case as c, gsm8k_ruleexec as r
def main():
 ap=argparse.ArgumentParser(); ap.add_argument('test'); ap.add_argument('--train',default='/tmp/gsm8k_train_full.jsonl'); a=ap.parse_args()
 rows=c.train_rows(a.train); rules=r.train_rules(a.train)
 n=0; hits={'generic':0,'ruleexec':0,'case':0,'oracle':0,'selector':0}; agree=0
 for l in open(a.test):
  d=json.loads(l); n+=1; gold=float(re.search(r'####\s*(-?[\d,]+)',d['answer']).group(1).replace(',',''))
  vals={'generic':g.solve(d['question']),'ruleexec':r.solve(d['question'],rules),'case':c.solve(d['question'],rows)}
  good={k:(v is not None and abs(float(v)-gold)<1e-6) for k,v in vals.items()}
  for k,v in good.items(): hits[k]+=v
  hits['oracle']+=any(good.values())
  # selector: 规则执行器优先；若 generic=ruleexec 取同值
  chosen=vals['ruleexec'] if vals['ruleexec'] is not None else vals['generic']
  hits['selector']+=(chosen is not None and abs(float(chosen)-gold)<1e-6)
  if vals['generic'] is not None and vals['ruleexec'] is not None and abs(float(vals['generic'])-float(vals['ruleexec']))<1e-6: agree+=1
 print(json.dumps({'n':n,'hits':hits,'generic_rule_agree':agree},ensure_ascii=False))
if __name__=='__main__': main()
