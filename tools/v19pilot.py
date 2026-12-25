#!/usr/bin/env python3
"""v0.19 pilot：变异 -> v17debug 修复 -> 固定源 -> 证据重跑 -> 知识账本。"""
import argparse, json, os, subprocess, sys, time

def apply_patch(src, patch):
    i=patch["pos"]
    if "insert" in patch: return src[:i+1]+patch["insert"]+src[i+1:]
    return src[:i]+patch["to"]+src[i+1:]

def main():
    ap=argparse.ArgumentParser(); ap.add_argument("db"); ap.add_argument("--max",type=int,default=8)
    ap.add_argument("--seed",default="tests/v17/bug_sum.c"); ap.add_argument("--outdir",default="/tmp/v19pilot")
    a=ap.parse_args(); os.makedirs(a.outdir,exist_ok=True)
    t=time.time(); learned=0
    subprocess.run(["python3","tools/v17mutate.py","--src",a.seed,"--outdir",os.path.join(a.outdir,"mut"),"--max",str(a.max)],check=True,capture_output=True)
    for f in sorted(os.listdir(os.path.join(a.outdir,"mut")))[:a.max]:
        p=os.path.join(a.outdir,"mut",f)
        r=subprocess.run(["python3","tools/v17debug.py","--src",p,"--input","5\n","--want","15","--max","400"],capture_output=True,text=True,timeout=120)
        try: res=json.loads(r.stdout.strip().splitlines()[-1])
        except Exception: continue
        if res.get("status") not in ("fixed","already_ok"): continue
        src=open(p,encoding="utf-8").read()
        if res.get("status")=="fixed": src=apply_patch(src,res["patch"])
        fixed=os.path.join(a.outdir,"fixed_"+f); open(fixed,"w",encoding="utf-8").write(src)
        stmt=f"修复 {f}：{res.get('patch')}"
        ev=f"python3 tools/v17lab.py --src {fixed} --input 5 --json"
        rr=subprocess.run(["python3","tools/v19knowledge.py",a.db,"add","--kind","skill","--statement",stmt,"--evidence",ev,"--expect","\"stdout\": \"15", "--source",f],capture_output=True,text=True)
        if '"learned"' in rr.stdout: learned+=1
    out=subprocess.run(["python3","tools/v19knowledge.py",a.db,"stats"],capture_output=True,text=True).stdout.strip()
    print(json.dumps({"mutations":a.max,"new_learned":learned,"seconds":round(time.time()-t,1),"stats":json.loads(out)}))
    return 0
if __name__=="__main__": sys.exit(main())
