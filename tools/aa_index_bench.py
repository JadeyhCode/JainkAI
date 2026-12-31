#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""aa_index_bench.py — 在 AA-Omniscience-Public 上量这个白箱 AI（人工核对，非官方榜单）。

口径（必须写清楚）：
  · 数据：ArtificialAnalysis/AA-Omniscience-Public（600 题、6 领域各 100，Apache-2.0，HF 公开）；
    它是 AA-Omniscience 的 10% 公开子集，**不是完整 3000 题**，也不等于 Artificial Analysis 官方分数。
  · 只喂题干（不含答案）；一题一个干净进程；不教、不调参、不挑题。
  · 判定：严格命中（答案规范化后相等/数值相等/多选题只出现那个字母）与宽松命中（标准答案作为子串出现）。
  · 明说不知道 → 弃答；答了但错 → 硬答。官方用 Gemini 2.5 Flash 做 grader；这里不用 LLM grader，
    只做确定性字符串/数值判定，所以与官方 AA-Omniscience 分数不可直接比较。
  · 本系统无 API、无工具调用、无联网；只支持 CLI 一问一答。
"""
import argparse, csv, json, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(ROOT, "_bench", "data", "aa_omniscience_public.csv")
OUT = os.path.join(ROOT, "_bench")
ABSTAIN = re.compile(r"(不太懂|不知道|没学过|不认识|没记过|不编|不会|真不会|不太会|没把握|拿不准|答不上|答不了|不确定|sorry|only answer yes/no|don't know|do not know|not sure|no idea)", re.I)

def norm(s):
    s = str(s).lower()
    s = re.sub(r"[\s~$\{\}\\\\,;:。，；：、\"'`]+", "", s)
    return s

def judge(gold, reply):
    g, r = norm(gold), norm(reply)
    if not g or not r: return False, False
    if g == r: return True, True
    try:
        if abs(float(g) - float(r)) < 1e-9: return True, True
    except Exception: pass
    loose = g in r
    if len(g) <= 2 and not loose:
        loose = len(r) <= 24 and g in r
    return False, loose

def ask(binary, model, text, max_line=1200):
    text = re.sub(r"\s+", " ", text).strip()
    lines = [text[i:i+max_line] for i in range(0, len(text), max_line)] or [""]
    stdin = "\n".join(lines) + "\n::quit\n"
    try:
        p = subprocess.run([binary, "--model", model], input=stdin, text=True,
                           capture_output=True, timeout=120)
        out = p.stdout
    except subprocess.TimeoutExpired:
        return ""
    replies = []
    for line in out.splitlines():
        i = line.find("AI > ")
        if i >= 0:
            replies.append(line[i+5:].strip())
    return replies[-1] if replies else ""

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default=os.path.join(ROOT, "model.bin"))
    ap.add_argument("--binary", default=os.path.join(ROOT, "build_aip"))
    ap.add_argument("--data", default=CACHE)
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--out-prefix", default="aa_omniscience")
    args = ap.parse_args()
    if not os.path.exists(args.data):
        sys.exit(f"缺数据 {args.data}；先从 hf-mirror.com/datasets/ArtificialAnalysis/AA-Omniscience-Public 下载")
    rows = list(csv.DictReader(open(args.data, encoding="utf-8")))
    if args.limit: rows = rows[:args.limit]
    os.makedirs(OUT, exist_ok=True)
    res_path = os.path.join(OUT, f"{args.out_prefix}_results.jsonl")
    strict = loose = abstain = wrong = empty = 0
    by_domain = {}
    with open(res_path, "w", encoding="utf-8") as f:
        for i, r in enumerate(rows, 1):
            reply = ask(args.binary, args.model, r["question"])
            s, l = judge(r["answer"], reply)
            flat = re.sub(r"\s+", "", reply)
            ab = bool(ABSTAIN.search(flat)) or not flat
            if s: strict += 1
            elif ab: abstain += 1
            else: wrong += 1
            loose += 1 if l else 0
            d = by_domain.setdefault(r["domain"], [0,0,0,0,0])
            d[0]+=1; d[1]+=s; d[2]+=ab; d[3]+= (not s and not ab); d[4]+=l
            f.write(json.dumps({"domain":r["domain"],"topic":r["topic"],"subtopic":r["subtopic"],
                "question_id":r["question_id"],"gold":str(r["answer"])[:200],"reply":reply[:300],
                "strict":s,"loose":l,"abstain":ab}, ensure_ascii=False)+"\n")
            if i % 50 == 0:
                print(f"  ... {i}/{len(rows)} 严格 {strict} 宽松 {loose} 弃答 {abstain} 硬答 {wrong}", flush=True)
    n = len(rows)
    def pct(x): return f"{100.0*x/n:.2f}%" if n else "n/a"
    lines = [f"# AA-Omniscience-Public（人工核对）· {os.path.basename(args.model)}\n",
             f"- 数据：`ArtificialAnalysis/AA-Omniscience-Public`（600 题、6 领域各 100，Apache-2.0；**10% 公开子集，非完整 3000 题**）",
             f"- 本次实测：**{n} 题**；一题一进程；只喂题干；不教/不调参/不挑题",
             f"- 判定：确定性字符串/数值判定（无 LLM grader），**与官方 AA-Omniscience 分数不可直接比较**",
             f"- 本系统无 API/工具/联网，仅 CLI 一问一答\n",
             "| 领域 | 题数 | 严格命中 | 弃答 | 硬答 | 宽松命中 |",
             "|---|---|---|---|---|---|"]
    for dom, d in sorted(by_domain.items(), key=lambda kv:-kv[1][0]):
        lines.append(f"| {dom} | {d[0]} | {d[1]} | {d[2]} | {d[3]} | {d[4]} |")
    lines.append(f"| **合计** | **{n}** | **{strict}** | **{abstain}** | **{wrong}** | **{loose}** |")
    lines.append("")
    lines.append(f"**严格命中 {strict}/{n}（{pct(strict)}）｜宽松命中 {loose}/{n}（{pct(loose)}）"
                 f"｜弃答 {abstain}/{n}（{pct(abstain)}）｜硬答 {wrong}/{n}（{pct(wrong)}）**")
    text = "\n".join(lines)
    open(os.path.join(OUT, f"{args.out_prefix}_summary.md"), "w", encoding="utf-8").write(text+"\n")
    print(); print(text)

if __name__ == "__main__":
    main()
