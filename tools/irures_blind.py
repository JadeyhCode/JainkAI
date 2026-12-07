#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""irures_blind.py — v0.11b：一阶二元归结（8 项）。"""
import os, shutil, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W = os.path.join(ROOT, "_t", "irures")
FILES = ("model.bin", "patterns.txt", "frames.txt", "relations.txt", "relations.schema")


def prep():
    shutil.rmtree(W, ignore_errors=True); os.makedirs(W, exist_ok=True)
    for f in FILES:
        s = os.path.join(ROOT, f)
        if os.path.isfile(s): shutil.copy2(s, W)


def run(text, env=None):
    e = dict(os.environ)
    if env: e.update(env)
    p = subprocess.run([os.path.join(ROOT, "build_aip"), "--model", "model.bin"],
                       input=(text.rstrip("\n") + "\n::quit\n").encode(),
                       capture_output=True, cwd=W, timeout=120, env=e)
    return (p.stdout + p.stderr).decode("utf-8", "replace")


def main():
    prep()
    mp = run("::gres prove Q(a) | P(a) ; ~P(?x) v Q(?x)\n")
    bad = run("::gres prove Q(b) | P(a) ; ~P(?x) v Q(?x)\n")
    ch = run("::gres prove R(a) | P(a) ; ~P(?x) v Q(?x) ; ~Q(?y) v R(?y)\n")
    fac = run("::gres prove P(a) | P(?x) v P(?y) ; ~P(a) v ~P(b)\n")
    off = run("::gres prove Q(a) | P(a) ; ~P(?x) v Q(?x)\n", {"AIP_NORES": "1"})
    sem = run("猫 属于 动物 吗\n")
    checks = [
        ("肯定前件", "status=proved" in mp),
        ("变量合一", "status=proved" in mp and "steps=" in mp),
        ("证明哈希", "hash=" in mp),
        ("链式", "status=proved" in ch),
        ("失败", "status=unknown" in bad),
        ("预算", "status=unknown" in bad),
        ("因子化", "status=proved" in fac),
        ("消融", "关（AIP_NORES=1" in off),
        ("语义不变", "对 ， 猫 -[属于]-> 动物" in sem),
        ("确定性", mp == run("::gres prove Q(a) | P(a) ; ~P(?x) v Q(?x)\n")),
    ]
    ok = sum(1 for _, g in checks if g)
    for n, g in checks: print("  [%s] %s" % ("OK" if g else "FAIL", n))
    print("=> irures 首跑：%d/%d" % (ok, len(checks)))
    return 0 if ok == len(checks) else 1


if __name__ == "__main__":
    sys.exit(main())
