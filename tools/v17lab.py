#!/usr/bin/env python3
"""v0.16c（原 v0.17a） 受限 C 执行器：复制到临时目录，gcc 编译，rlimit+timeout 运行。
不联网（有 unshare 则用 -n，否则报告 no_net_unavailable）；不读任务外文件。"""
import argparse, json, os, resource, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def limits():
    resource.setrlimit(resource.RLIMIT_CPU, (2, 2))
    resource.setrlimit(resource.RLIMIT_AS, (256 * 1024 * 1024, 256 * 1024 * 1024))
    resource.setrlimit(resource.RLIMIT_FSIZE, (1024 * 1024, 1024 * 1024))
    resource.setrlimit(resource.RLIMIT_NOFILE, (32, 32))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--input", default="")
    ap.add_argument("--timeout", type=float, default=2.0)
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    if not os.path.isfile(a.src):
        print(json.dumps({"status": "missing_src", "src": a.src})); return 2
    tmp = tempfile.mkdtemp(prefix="v17lab-", dir=os.path.join(ROOT, "_t") if os.path.isdir(os.path.join(ROOT, "_t")) else None)
    try:
        src = os.path.join(tmp, "prog.c"); shutil.copyfile(a.src, src)
        exe = os.path.join(tmp, "prog")
        cp = subprocess.run(["gcc", "-std=c11", "-O0", "-Wall", "-Wextra", "-o", exe, src],
                            capture_output=True, text=True, timeout=20)
        if cp.returncode != 0:
            print(json.dumps({"status": "compile_error", "stderr": cp.stderr[-2000:]})); return 1
        cmd = [exe]
        try:
            has_unshare = subprocess.run(["unshare", "-n", "true"], capture_output=True).returncode == 0
        except Exception:
            has_unshare = False
        net = "unshare-n" if has_unshare else "no_net_unavailable"
        if has_unshare:
            cmd = ["unshare", "-n"] + cmd
        try:
            p = subprocess.run(cmd, input=a.input, capture_output=True, text=True,
                               timeout=a.timeout, preexec_fn=limits)
            print(json.dumps({"status": "ok" if p.returncode == 0 else "exit_nonzero",
                              "rc": p.returncode, "stdout": p.stdout[-2000:], "stderr": p.stderr[-2000:],
                              "net": net}, ensure_ascii=False))
            return 0 if p.returncode == 0 else 1
        except subprocess.TimeoutExpired:
            print(json.dumps({"status": "timeout", "net": net})); return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == "__main__":
    sys.exit(main())
