#!/usr/bin/env python3
"""v0.16c（原 v0.17d） 变异课程：对 C 源码做单点变异，生成候选 bug 程序。"""
import argparse, json, os

OPS = {"+": ["-", "*"], "-": ["+"], "*": ["+", "/"], "/": ["*"], "%": ["*"], "<": ["<=", ">"], ">": [">=", "<"], "=": ["=="]}
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True); ap.add_argument("--outdir", required=True)
    ap.add_argument("--max", type=int, default=12)
    a = ap.parse_args()
    src = open(a.src, encoding="utf-8").read(); os.makedirs(a.outdir, exist_ok=True)
    variants = []
    for i, ch in enumerate(src):
        if ch not in OPS: continue
        for rep in OPS[ch]:
            if len(variants) >= a.max: break
            name = f"mut{len(variants):03d}.c"
            open(os.path.join(a.outdir, name), "w", encoding="utf-8").write(src[:i] + rep + src[i+1:])
            variants.append({"file": name, "pos": i, "from": ch, "to": rep})
        if len(variants) >= a.max: break
    print(json.dumps({"source": a.src, "variants": len(variants), "items": variants}, ensure_ascii=False))
    return 0
if __name__ == "__main__":
    raise SystemExit(main())
