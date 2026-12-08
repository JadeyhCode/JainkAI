#!/usr/bin/env python3
"""v0.14e 基线协议：local / human-template / OpenAI-compatible endpoint."""
import argparse, csv, json, os, subprocess, sys, urllib.request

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
    ap.add_argument("--mode", choices=["local", "human-template", "human-score", "llm"], default="local")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    items = load()
    if a.mode == "local":
        rows = run_local(items)
        total = len(rows); solved = sum(r["solve"] for r in rows)
        print(json.dumps({"baseline": "local", "solved": solved, "total": total, "rows": rows}, ensure_ascii=False))
        return 0
    if a.mode == "human-score":
        path = a.out or "tests/v14/human-template.csv"
        rows = list(csv.DictReader(open(path, encoding="utf-8")))
        filled = [r for r in rows if (r.get("human_answer") or "").strip()]
        if not filled:
            print(json.dumps({"baseline": "human", "filled": 0, "total": len(rows), "reason": "template empty"}, ensure_ascii=False))
            return 0
        correct = sum(1 for r in filled if r["human_answer"].strip() in r["answer"])
        print(json.dumps({"baseline": "human", "filled": len(filled), "correct": correct, "total": len(rows)}, ensure_ascii=False))
        return 0
    if a.mode == "human-template":
        out = a.out or "tests/v14/human-template.csv"
        with open(out, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f); w.writerow(["id", "domain", "question", "answer", "choices", "human_answer"])
            for it in items: w.writerow([it["id"], it["domain"], it["question"], it["answer"], "/".join(it["choices"]), ""])
        print(f"human-template={out}")
        return 0
    url = os.environ.get("V14_LLM_URL"); key = os.environ.get("V14_LLM_KEY")
    if not url or not key:
        print(json.dumps({"baseline": "NA", "reason": "V14_LLM_URL/V14_LLM_KEY 未设置"}, ensure_ascii=False))
        return 2
    model = os.environ.get("V14_LLM_MODEL", "gpt-4o-mini")
    rows = []
    for it in items:
        prompt = it["question"] + " 请只回答以下之一：" + "/".join(it["choices"]) + "。"
        body = json.dumps({"model": model, "temperature": 0,
                           "messages": [{"role": "user", "content": prompt}]}).encode()
        req = urllib.request.Request(url, data=body, headers={
            "Content-Type": "application/json", "Authorization": "Bearer " + key})
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                data = json.loads(resp.read().decode())
            text = data["choices"][0]["message"]["content"]
            rows.append({"id": it["id"], "answer": text.strip(), "solve": it["answer"] in text})
        except Exception as e:
            rows.append({"id": it["id"], "error": str(e), "solve": False})
    print(json.dumps({"baseline": "llm", "model": model, "solved": sum(r["solve"] for r in rows),
                      "total": len(rows), "rows": rows}, ensure_ascii=False))
    return 0

if __name__ == "__main__":
    sys.exit(main())
