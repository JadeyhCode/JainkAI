#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v0.16c（原 v0.17j）：把 semdebug 找到的**真实补丁**翻译成 rw.h 可执行规格。
输入：v17semdebug 的 JSON（含 hypothesis + patch{pos,from,to}）+ 源文件。
输出：TAB 规格行 `lhs \t rhs \t sentence \t expected \t cost`：
  - lhs/rhs 由假设生成（与 v17patch_graph.py 的 rewrite_for 对齐）；
  - sentence 从源文件 patch.pos 附近的真实 token 窗口抽取（不是硬编码）；
  - expected = 把 sentence 里的 from 替换成 to。
C 侧 v17rw_real.c 读此规格，用 rw_apply 真执行并核对 output==expected。
"""
import argparse, json, re, sys

def tokens_around(src, pos, frm):
    """取 patch.pos 处算子的最小三元上下文：`左操作数 算子 右操作数`。
    rw_apply 要求整句匹配 `?x op ?y`，所以句子必须恰好三项。"""
    # 左侧：从 pos 往前取标识符/数字（跳过空格）
    i = pos - 1
    while i >= 0 and src[i] in ' \t': i -= 1
    j = i
    while j >= 0 and re.match(r"[\w]", src[j]): j -= 1
    left = src[j+1:i+1]
    # 右侧：从 pos+len(frm) 往后取标识符/数字
    k = pos + len(frm)
    while k < len(src) and src[k] in ' \t': k += 1
    m = k
    while m < len(src) and re.match(r"[\w]", src[m]): m += 1
    right = src[k:m]
    if not left or not right:
        return ""
    return f"{left} {frm} {right}"

def rw_spec(hyp, frm, to, sentence, cost):
    """按假设生成 rw.h 的 lhs / rhs / 改写后句子。"""
    if hyp == "H1_loop_bound":
        lhs, rhs = f"?x {frm} ?y", f"?x {to} ?y"
    elif hyp.startswith("H2_arith"):
        lhs, rhs = f"?x {frm} ?y", f"?x {to} ?y"
    elif hyp == "H3_loop_start":
        lhs, rhs = f"i = {frm}", f"i = {to}"
    else:
        return None
    st = sentence.split()
    # 找到窗口中第一个 from token，替换成 to（保持真实上下文）
    expected = st[:]
    for i, t in enumerate(expected):
        if t == frm:
            expected[i] = to
            break
    else:
        return None
    return lhs, rhs, " ".join(st), " ".join(expected), str(cost)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--patch", required=True, help="v17semdebug JSON")
    ap.add_argument("--src", required=True, help="被修的 C 源文件")
    ap.add_argument("--out", default="", help="规格输出文件（默认 stdout）")
    a = ap.parse_args()
    data = json.load(open(a.patch, encoding="utf-8"))
    if data.get("status") != "fixed":
        print(json.dumps({"status": "skip", "reason": "not_fixed"}, ensure_ascii=False), file=sys.stderr)
        return 0
    src = open(a.src, encoding="utf-8").read()
    pos = data["patch"]["pos"]
    frm = data["patch"]["from"]
    to = data["patch"]["to"]
    sentence = tokens_around(src, pos, frm)
    cost = 1 if data["hypothesis"] == "H1_loop_bound" else 2
    spec = rw_spec(data["hypothesis"], frm, to, sentence, cost)
    if not spec:
        print(json.dumps({"status": "skip", "reason": "no_rw_mapping"}, ensure_ascii=False), file=sys.stderr)
        return 0
    lhs, rhs, sent, expected, c = spec
    line = "\t".join([lhs, rhs, sent, expected, c])
    if a.out:
        open(a.out, "w", encoding="utf-8").write(line + "\n")
        print(json.dumps({"hypothesis": data["hypothesis"], "spec": line}, ensure_ascii=False))
    else:
        print(line)
    return 0

if __name__ == "__main__":
    sys.exit(main())
