#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v0.16c（原 v0.17g） 语义补丁搜索（白盒、非盲搜）：
与 v17debug.py 的“逐字符枚举”不同，本工具先对源程序做结构化假设，再按
语义先验排序候选补丁，逐个编译/运行验证：
  H1 循环边界 off-by-one：条件里的 < -> <= / <= -> < / > -> >= / >= -> >
  H2 算术算子替换：只在表达式位置（printf 实参 / 赋值右值）换 + - * / %，
     并按“期望值与基线值的关系”排序（放大→优先 *，缩小→优先 +，平方/倍增互推）
  H3 常量微调：表达式里的 0/1 与变量起点（i=0 <-> i=1）
候选带 hypothesis 标签，结果是“可解释的补丁”，不是碰运气。

用法：python3 tools/v17semdebug.py --src f.c --input '21\\n' --want 42 [--probe '5\\n:10']
"""
import argparse, json, os, re, resource, shutil, subprocess, sys, tempfile

ARITH = "+-*/%"
REL = ("<=", ">=", "<", ">")


def limits():
    resource.setrlimit(resource.RLIMIT_CPU, (1, 1))
    resource.setrlimit(resource.RLIMIT_AS, (128 * 1024 * 1024, 128 * 1024 * 1024))
    resource.setrlimit(resource.RLIMIT_NOFILE, (32, 32))


def run(src, inp, tmp):
    path = os.path.join(tmp, "x.c")
    exe = os.path.join(tmp, "x")
    open(path, "w").write(src)
    cp = subprocess.run(["gcc", "-std=c11", "-O0", "-o", exe, path],
                        capture_output=True, text=True, timeout=10)
    if cp.returncode != 0:
        return None, "compile_error"
    try:
        p = subprocess.run([exe], input=inp, capture_output=True, text=True,
                           timeout=2, preexec_fn=limits)
        return p.stdout.strip(), "ok" if p.returncode == 0 else "exit"
    except subprocess.TimeoutExpired:
        return None, "timeout"


def _skip_strings(src):
    """返回每个下标是否在字符串字面量内（含转义）。printf("%ld\n", ...) 里的 %
    不是算术算子——v0.16c 发现这个 bug 会让 H2 去改格式符。"""
    in_str = [False] * (len(src) + 1)
    i = 0
    quote = None
    while i < len(src):
        c = src[i]
        if quote is None:
            if c in ('"', "'"):
                quote = c
                in_str[i] = True
        else:
            in_str[i] = True
            if c == '\\' and i + 1 < len(src):
                in_str[i + 1] = True
                i += 1
            elif c == quote:
                quote = None
        i += 1
    return in_str


def expr_positions(src):
    """表达式位置：printf 实参、赋值右值里的算术算子下标（跳过字符串字面量）。"""
    in_str = _skip_strings(src)
    sites = []
    for m in re.finditer(r"printf\s*\([^;]*", src):
        for i in range(m.start(), m.end()):
            if src[i] in ARITH and not in_str[i]:
                sites.append((i, "arith_output"))
    for m in re.finditer(r"=\s*([^;=]+);", src):
        for i in range(m.start(1), m.end(1)):
            if src[i] in ARITH and not in_str[i]:
                sites.append((i, "arith_assign"))
    return sites


def rel_positions(src):
    """关系算子站点：for/while 条件内 + 所有比较表达式（排除 #include 行）。
    v0.16c 泛化时发现 max3 的 `a<b` 在三元表达式里，不在循环内——循环限定会漏掉它。"""
    sites = []
    for i, line_start in [(m.start(), m.start()) for m in re.finditer(r"<|>", src)]:
        line_no = src.count("\n", 0, i)
        line_end = src.find("\n", i)
        if line_end < 0: line_end = len(src)
        line = src[src.rfind("\n", 0, i) + 1:line_end]
        if "#include" in line:
            continue
        sites.append(i)
    return sites
    return sites


def number_context(base, want, inp):
    """从输入/基线/期望推断函数类别先验，返回算子偏好列表（高到低）。"""
    try:
        n = float(inp.strip().split()[0])
        w = float(want)
    except Exception:
        return ["*", "+", "-", "/", "%"]
    prefs = []
    if abs(w - n * n) < max(1.0, abs(w) * 1e-6):
        prefs += ["*"]
    if abs(w - 2 * n) < max(1.0, abs(w) * 1e-6):
        prefs += ["+"]
    return prefs + [o for o in ("*", "+", "-", "/", "%") if o not in prefs]


def hypotheses(src, base, want, inp, max_cands):
    """生成并排序语义候选补丁：[(hypothesis, patch_desc, new_src)]。"""
    out = []
    # H1 循环边界：任意关系算子 <-> {<, <=, >, >=} 的其余三种（不再只看 ±1 相邻，
    # 也不再用 "差值接近输入" 的启发式门控——<= → > 会让循环整段不执行，基线=0，
    # 差值很大但正确补丁仍是 H1）。候选只有 3×关系站点数，始终先试，代价可忽略。
    for i in rel_positions(src):
        old = "<=" if src.startswith("<=", i) else (">=" if src.startswith(">=", i)
             else ("<" if src.startswith("<", i) else (">" if src.startswith(">", i) else None)))
        if old is None:
            continue
        for new in ("<", "<=", ">", ">="):
            if new == old:
                continue
            out.append(("H1_loop_bound", {"pos": i, "from": old, "to": new},
                        src[:i] + new + src[i + len(old):]))
    prefs = number_context(base, want, inp) if base is not None else ["*", "+", "-", "/", "%"]
    sites = expr_positions(src)
    for op in prefs:
        for i, cat in sites:
            if src[i] != op:
                continue
            for to in ("+", "-", "*", "/", "%"):
                if to == op:
                    continue
                out.append(("H2_arith_" + cat, {"pos": i, "from": op, "to": to},
                            src[:i] + to + src[i + 1:]))
    for m in re.finditer(r"(i\s*=\s*)([01])", src):
        old = m.group(2)
        new = "1" if old == "0" else "0"
        i = m.start(2)
        out.append(("H3_loop_start", {"pos": i, "from": old, "to": new},
                    src[:i] + new + src[i + 1:]))
    seen = set()
    uniq = []
    for h, p, s in out:
        if s in seen:
            continue
        seen.add(s)
        uniq.append((h, p, s))
        if len(uniq) >= max_cands:
            break
    return uniq


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--input", default="")
    ap.add_argument("--want", required=True)
    ap.add_argument("--probe", action="append", default=[],
                    help="额外验证样例 input:want，可多次；避免只拟合单一输入")
    ap.add_argument("--max", type=int, default=400)
    a = ap.parse_args()
    src = open(a.src, encoding="utf-8").read()
    probes = [(a.input, a.want)]
    for p in a.probe:
        if ":" in p:
            inp, want = p.split(":", 1)
            probes.append((inp, want))
    tmp = tempfile.mkdtemp(prefix="v17sem-")
    try:
        base, st = run(src, probes[0][0], tmp)
        if base == probes[0][1] and all(run(src, i, tmp)[0] == w for i, w in probes[1:]):
            print(json.dumps({"status": "already_ok", "output": base}, ensure_ascii=False))
            return 0
        tried = 0
        for hyp, patch, cand in hypotheses(src, base, a.want, a.input, a.max):
            out, st = run(cand, probes[0][0], tmp)
            tried += 1
            if out != probes[0][1]:
                continue
            if all(run(cand, i, tmp)[0] == w for i, w in probes[1:]):
                print(json.dumps({"status": "fixed", "hypothesis": hyp, "tried": tried,
                                  "patch": patch, "output": out,
                                  "probes": len(probes)}, ensure_ascii=False))
                return 0
        print(json.dumps({"status": "not_fixed", "tried": tried,
                          "baseline": base, "st": st}, ensure_ascii=False))
        return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
