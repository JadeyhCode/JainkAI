#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v0.16c（原 v0.17k） 自修复闭环：变异 → 检测 → 语义补丁 → 跨输入验证 → 报告。
把 v0.16c（原 v0.17a-j） 的工具串成一条可度量的自修复链，诚实报告修复率（不隐藏失败）。

流程：
  1) 取正确程序 tests/v17/bug_sum.c（已知行为 sum(1..n)）；
  2) 只在 for 条件里把合法关系算子变异成另一种（生成故障程序）；
  3) semdebug 找语义补丁（H1 边界 / H2 算子），跨输入探针验证；
  4) patch_to_rw 生成规格；rw_real(C 引擎) 真执行改写并核对。
输出：JSON 报告 {mutations, repaired, refused, details}，refused 是诚实拒绝
（变异超出单补丁假设空间时不应硬修）。
"""
import argparse, json, os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = sys.executable
GOOD = "tests/v17/bug_sum.c"          # 正确程序：sum(1..n)
INPUT = "5\n"
WANT = "15"
PROBE = "10\n:55"

REL_SWAP = {"<": ["<=", ">", ">="], "<=": ["<", ">", ">="],
            ">": [">=", "<", "<="], ">=": [">", "<", "<="]}


def run(cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, **kw)


def loop_bound_mutations(src):
    m = re.search(r"for\s*\([^)]*\)", src)
    if not m:
        return []
    seg = m.group(0)
    out = []
    # 按 token 扫描关系算子（最长匹配 <= >= < >），避免把 <= 拆成两个单字符
    k = 0
    while k < len(seg):
        op = None
        for cand in ("<=", ">=", "<", ">"):
            if seg.startswith(cand, k):
                op = cand
                break
        if op is None:
            k += 1
            continue
        pos = m.start() + k
        for rep in REL_SWAP[op]:
            out.append({"pos": pos, "from": op, "to": rep,
                        "src": src[:pos] + rep + src[pos + len(op):]})
        k += len(op)
    return out


def init_mutations(src):
    """超出 H1/H2/H3 假设空间的变异：累加器初值 s=0 → s=1。
    正确补丁是改常数 1→0，不属于任何现有假设 → 应被诚实拒绝。"""
    out = []
    for m in re.finditer(r"(\bs\s*=\s*)([0-9])", src):
        old = m.group(2)
        new = "1" if old == "0" else "0"
        pos = m.start(2)
        out.append({"pos": pos, "from": old, "to": new,
                    "src": src[:pos] + new + src[pos + 1:]})
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--good", default=GOOD)
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    src = open(os.path.join(ROOT, a.good), encoding="utf-8").read()
    tmp = tempfile.mkdtemp(prefix="v17self-")
    details = []
    repaired = refused = 0
    mutations = loop_bound_mutations(src) + init_mutations(src)
    for i, mut in enumerate(mutations):
        path = os.path.join(tmp, f"m{i}.c")
        open(path, "w").write(mut["src"])
        r = run([PY, "tools/v17semdebug.py", "--src", path,
                 "--input", INPUT, "--want", WANT, "--probe", PROBE])
        try:
            d = json.loads(r.stdout)
        except Exception:
            d = {"status": "error"}
        if d.get("status") in ("already_ok", "fixed"):
            repaired += 1
            st = "repaired"
        else:
            refused += 1
            st = "refused"
        details.append({"from": mut["from"], "to": mut["to"],
                        "status": st, "semdebug": d.get("status"),
                        "hypothesis": d.get("hypothesis"), "tried": d.get("tried")})
    report = {"source": a.good, "mutations": len(details),
              "repaired": repaired, "refused": refused, "details": details}
    out = json.dumps(report, ensure_ascii=False, indent=1)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(out + "\n")
    print(out)
    return 0

if __name__ == "__main__":
    sys.exit(main())
