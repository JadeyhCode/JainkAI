#!/usr/bin/env python3
"""v0.14e 基线协议：local / human-template / OpenAI-compatible endpoint."""
import argparse, csv, json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASES = os.path.join(ROOT, "tests/v14/baseline.jsonl")

def load():
    return [json.loads(x) for x in open(CASES, encoding="utf-8") if x.strip()]

def run_local(items):
    out = []
    for it in items:
        p = subprocess.run([os.path.join(ROOT, "build_aip"), "--model", os.path.join(ROOT, "model.bin")],
                           input=it["command"] + "\n::quit\n", text=True, capture_output=True, timeout=60)
        ok = it["expected"] in p.stdout
        out.append({"id": it["id"], "domain": it["domain"], "solve": bool(ok)})
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["local", "human-template", "llm"], default="local")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    items = load()
    if a.mode == "local":
        rows = run_local(items)
        total = len(rows); solved = sum(r["solve"] for r in rows)
        print(json.dumps({"baseline": "local", "solved": solved, "total": total, "rows": rows}, ensure_ascii=False))
        return 0
    if a.mode == "human-template":
        out = a.out or "tests/v14/human-template.csv"
        with open(out, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f); w.writerow(["id", "domain", "question", "expected", "human_answer", "correct"])
            for it in items: w.writerow([it["id"], it["domain"], it["question"], it["expected"], "", ""])
        print(f"human-template={out}")
        return 0
    url = os.environ.get("V14_LLM_URL"); key = os.environ.get("V14_LLM_KEY")
    if not url or not key:
        print(json.dumps({"baseline": "NA", "reason": "V14_LLM_URL/V14_LLM_KEY 未设置"}, ensure_ascii=False))
        return 2
    print(json.dumps({"baseline": "NA", "reason": "endpoint 已配置但未实现调用；先不伪跑"}, ensure_ascii=False))
    return 2

if __name__ == "__main__":
    sys.exit(main())
