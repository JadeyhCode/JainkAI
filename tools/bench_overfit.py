#!/usr/bin/env python3
"""v0.20 榜单基线对照：答案记忆（污染）vs 留出。
只测已有 benchmark 题，不进入知识账本；输出明确标注 contaminated。"""
import argparse, json, re
def norm(q): return re.sub(r"\s+"," ",q.strip().lower())
def load(p):
 out=[]
 for line in open(p,encoding="utf-8"):
  line=line.strip()
  if not line: continue
  d=json.loads(line); m=re.search(r"####\s*(-?[\d,]+)",d.get("answer",""))
  if m: out.append((norm(d["question"]),int(m.group(1).replace(",","")),d["question"]))
 return out
def main():
 ap=argparse.ArgumentParser(); ap.add_argument("--data",default="tests/data/gsm8k_test20.jsonl"); ap.add_argument("--json",action="store_true")
 a=ap.parse_args(); rows=load(a.data); n=len(rows)
 # 污染：题目答案全部入表，再测同一批
 lut={q:ans for q,ans,_ in rows}; seen=sum(1 for q,ans,_ in rows if lut.get(q)==ans)
 # 留出：奇偶各半，训练一半、测另一半
 tr=[r for i,r in enumerate(rows) if i%2==0]; te=[r for i,r in enumerate(rows) if i%2==1]
 lut2={q:ans for q,ans,_ in tr}; held=sum(1 for q,ans,_ in te if lut2.get(q)==ans)
 r={"total":n,"contaminated_seen_acc":seen/n if n else 0,"heldout_n":len(te),"heldout_acc":held/len(te) if te else 0}
 print(json.dumps(r) if a.json else f"total={n} contaminated_seen={seen}/{n} heldout={held}/{len(te)}")
 return 0
if __name__=="__main__": raise SystemExit(main())
