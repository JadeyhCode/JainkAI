#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""releasefinal_blind.py — v0.09i §14.7 发布收尾清单首跑。"""
import os,shutil,subprocess,sys
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); W=os.path.join(ROOT,"_t","releasefinal")
FILES=("model.bin","patterns.txt","frames.txt","relations.txt","relations_beh.txt","dims.txt","relprops.txt","policy.txt")
def prep():
    shutil.rmtree(W,ignore_errors=True); os.makedirs(W,exist_ok=True)
    for f in FILES:
        s=os.path.join(ROOT,f)
        if os.path.isfile(s): shutil.copy2(s,W)
def run(text,env_extra=None):
    e=dict(os.environ)
    if env_extra: e.update(env_extra)
    p=subprocess.run([os.path.join(ROOT,"build_aip"),"--model","model.bin"],input=("::notepad off\n::char off\n"+text.rstrip("\n")+"\n::quit\n").encode(),capture_output=True,cwd=W,timeout=300,env=e)
    return (p.stdout+p.stderr).decode("utf-8","replace")
def main():
    prep(); out=run("::releasecheck full\n")
    checks=[("四项齐全","probes=oldmodel,charp95,suiteaudit,blindcalib" in out),("基础版本行","AIP_VERSION=0.17a MODEL_VERSION=18 IR_FRONT=3" in out),("只读快照","status=snapshot" in out)]
    checks.append(("非 full 无探针行","probes=" not in run("::releasecheck\n")))
    checks.append(("确定",out.splitlines()[-2:]==run("::releasecheck full\n").splitlines()[-2:]))
    checks.append(("消融","发布] 关（AIP_NORELEASECHECK=1" in run("::releasecheck full\n",env_extra={"AIP_NORELEASECHECK":"1"})))
    checks.append(("语义不变","对 ， 猫 -[属于]-> 动物" in run("猫 属于 动物 吗\n")))
    ok=sum(1 for _,g in checks if g)
    for n,g in checks: print("  [%s] %s"%("OK" if g else "FAIL",n))
    print("=> 发布收尾清单首跑：%d/%d"%(ok,len(checks))); return 0 if ok==len(checks) else 1
if __name__=="__main__": sys.exit(main())
