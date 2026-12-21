#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v0.16c（原 v0.17g'） 补丁上图（目标：让调试闭环可审计，而不是 Python 字符串替换）：
把 v17semdebug 的语义补丁假设编码成图事实 + rw.h 风格重写（lhs => rhs cost），
输出 TAB 分隔三元组（`:ingest` 可吃）与重写规则文本，供 C 图引擎审查/回放。

图事实模式（一条补丁 = 一个节点 + 五条边）：
  补丁:<id>   类型   补丁
  补丁:<id>   假设   H1_loop_bound | H2_arith | H3_loop_start
  补丁:<id>   位置   <字节下标>
  补丁:<id>   改写   <from> -> <to>
  补丁:<id>   来源   <源文件名>

重写规则（对齐 rw.h 的 `lhs => rhs cost=N`，变量用 ?x）：
  循环边界： ?x < ?y => ?x <= ?y  cost=1
  算子替换： op <old> => op <new>  cost=2
保持变量只在 lhs 绑定、rhs 只引用已绑定变量（rw.h 的 RW_UNBOUND 约束）。
"""
import argparse, json, re, sys


def facts_from_patch(pid, patch, hypothesis, src_name):
    pos = patch.get("pos")
    old = patch.get("from")
    new = patch.get("to")
    return [
        (f"补丁:{pid}", "类型", "补丁"),
        (f"补丁:{pid}", "假设", hypothesis),
        (f"补丁:{pid}", "位置", str(pos)),
        (f"补丁:{pid}", "改写", f"{old} -> {new}"),
        (f"补丁:{pid}", "来源", src_name),
    ]


def rewrite_for(hypothesis, old, new):
    """返回 rw.h 风格规则文本；None 表示该类补丁尚无对应图重写。"""
    if hypothesis == "H1_loop_bound":
        return f"?x {old} ?y => ?x {new} ?y cost=1"
    if hypothesis.startswith("H2_arith"):
        return f"op {old} => op {new} cost=2"
    if hypothesis == "H3_loop_start":
        return f"i = {old} => i = {new} cost=1"
    return None


def verify_rw_shape(rule):
    """本地静态检查：lhs 变量必须在 rhs 之前绑定；rhs 不含通配 '_'。"""
    if not rule or "=>" not in rule:
        return False
    lhs, rhs = rule.split("=>", 1)
    if "_" in rhs:
        return False
    bound = set(re.findall(r"\?\w+", lhs))
    used = set(re.findall(r"\?\w+", rhs))
    return used <= bound


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--patch", required=True, help="v17semdebug 的 JSON 输出文件")
    ap.add_argument("--out", default="", help="三元组输出文件（默认 stdout）")
    a = ap.parse_args()
    data = json.load(open(a.patch, encoding="utf-8"))
    if data.get("status") != "fixed":
        print(json.dumps({"status": "skip", "reason": "not_fixed"}, ensure_ascii=False))
        return 0
    hyp = data["hypothesis"]
    patch = data["patch"]
    src = data.get("src", "unknown.c")
    pid = f"p{patch.get('pos', 0)}_{hyp}"
    facts = facts_from_patch(pid, patch, hyp, src)
    rw = rewrite_for(hyp, patch.get("from"), patch.get("to"))
    lines = ["\t".join(f) for f in facts]
    out = {"id": pid, "hypothesis": hyp, "facts": facts,
           "rewrite": rw, "rw_shape_ok": verify_rw_shape(rw)}
    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        print(json.dumps(out, ensure_ascii=False))
    else:
        print("\n".join(lines))
        print(json.dumps(out, ensure_ascii=False), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
