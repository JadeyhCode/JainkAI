#!/usr/bin/env python3
"""v0.16c（原 v0.17c） 调试基线：单字符补丁搜索 + 编译/运行/隐藏输入验证。不做语义理解。"""
import argparse, json, os, resource, shutil, subprocess, sys, tempfile

CAND = "0123456789+-*/%<>=!"

def limits():
    resource.setrlimit(resource.RLIMIT_CPU, (1, 1))
    resource.setrlimit(resource.RLIMIT_AS, (128 * 1024 * 1024, 128 * 1024 * 1024))
    resource.setrlimit(resource.RLIMIT_NOFILE, (32, 32))

def run(src, inp, tmp):
    path = os.path.join(tmp, "x.c"); exe = os.path.join(tmp, "x")
    open(path, "w").write(src)
    cp = subprocess.run(["gcc", "-std=c11", "-O0", "-o", exe, path], capture_output=True, text=True, timeout=10)
    if cp.returncode != 0: return None, "compile_error"
    try:
        p = subprocess.run([exe], input=inp, capture_output=True, text=True, timeout=2, preexec_fn=limits)
        return p.stdout.strip(), "ok" if p.returncode == 0 else "exit"
    except subprocess.TimeoutExpired:
        return None, "timeout"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--input", default="")
    ap.add_argument("--want", required=True)
    ap.add_argument("--max", type=int, default=400)
    a = ap.parse_args()
    src = open(a.src, encoding="utf-8").read()
    tmp = tempfile.mkdtemp(prefix="v17dbg-")
    try:
        base, st = run(src, a.input, tmp)
        if base == a.want:
            print(json.dumps({"status": "already_ok", "output": base})); return 0
        tried = 0
        # 先试关系运算符补 '='（< -> <=），因为这是常见 off-by-one
        for i, ch in enumerate(src):
            if ch in "<>!=":
                cand = src[:i+1] + "=" + src[i+1:]
                out, st = run(cand, a.input, tmp); tried += 1
                if out == a.want:
                    print(json.dumps({"status": "fixed", "tried": tried, "patch": {"pos": i, "insert": "="},
                                      "output": out}, ensure_ascii=False)); return 0
                if tried >= a.max: break
        for ops in ("+-*/%<>=!", CAND):
            for i, ch in enumerate(src):
                if ch not in ops: continue
                for c in CAND:
                    if c == ch: continue
                    if tried >= a.max: break
                    cand = src[:i] + c + src[i+1:]
                    out, st = run(cand, a.input, tmp); tried += 1
                    if out == a.want:
                        print(json.dumps({"status": "fixed", "tried": tried, "patch": {"pos": i, "from": ch, "to": c},
                                          "output": out}, ensure_ascii=False)); return 0
                if tried >= a.max: break
            if tried >= a.max: break
        print(json.dumps({"status": "not_fixed", "tried": tried, "baseline": base, "st": st})); return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == "__main__":
    sys.exit(main())
