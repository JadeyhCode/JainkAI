#!/usr/bin/env python3
"""v0.19 证据重跑：按账本 id 取 program/input/want，编译运行，仅输出匹配才 rc=0。"""
import argparse, os, sqlite3, subprocess, sys, tempfile
ap=argparse.ArgumentParser(); ap.add_argument("--db",required=True); ap.add_argument("--id",required=True)
a=ap.parse_args(); c=sqlite3.connect(a.db)
r=c.execute("SELECT code,input,want FROM knowledge WHERE id=?",(a.id,)).fetchone()
if not r: print("missing"); sys.exit(2)
code,inp,want=r
with tempfile.TemporaryDirectory() as d:
    src=os.path.join(d,"x.c"); exe=os.path.join(d,"x"); open(src,"w").write(code)
    cp=subprocess.run(["gcc","-std=c11","-O0","-o",exe,src],capture_output=True,text=True,timeout=20)
    if cp.returncode: print("compile_error"); sys.exit(3)
    try: p=subprocess.run([exe],input=inp+"\n",capture_output=True,text=True,timeout=2)
    except subprocess.TimeoutExpired: print("timeout"); sys.exit(4)
    out=p.stdout.strip(); print(out)
    sys.exit(0 if p.returncode==0 and out==want else 5)
