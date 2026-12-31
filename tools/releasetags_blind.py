#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""releasetags_blind.py — v0.09i §14.8 发布标签清单首跑。"""
import os,shutil,subprocess,sys
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); W=os.path.join(ROOT,"_t","releasetags")
FILES=("model.bin","patterns.txt","frames.txt","relations.txt","relations_beh.txt","dims.txt","relprops.txt","policy.txt")
def prep():
    shutil.rmtree(W,ignore_errors=True); os.makedirs(W,exist_ok=True)
    for f in FILES:
        s=os.path.join(ROOT,f)
        if os.path.isfile(s): shutil.copy2(s,W)
    g=os.path.join(W,"gd");os.makedirs(os.path.join(g,"refs","tags"),exist_ok=True)
    open(os.path.join(g,"packed-refs"),"w").write("# pack\nabc refs/tags/V0.09b\n")
    open(os.path.join(g,"refs","tags","V0.09c"),"w").write("def\n")
    open(os.path.join(g,"refs","tags","other"),"w").write("x\n")
def run(text,env_extra=None):
    e=dict(os.environ)
    if env_extra: e.update(env_extra)
    p=subprocess.run([os.path.join(ROOT,"build_aip"),"--model","model.bin"],input=("::notepad off\n::char off\n"+text.rstrip("\n")+"\n::quit\n").encode(),capture_output=True,cwd=W,timeout=300,env=e)
    return (p.stdout+p.stderr).decode("utf-8","replace")
def main():
    prep(); out=run("::releasetags gd\n")
    checks=[("列两个V标签","V0.09b" in out and "V0.09c" in out and "共 2 个 V* 标签" in out),("排除非V","other" not in out),("报当前版本","AIP_VERSION=0.17a" in out)]
    checks.append(("空目录提示","没有 V* 标签" in run("::releasetags gd/refs\n")))
    checks.append(("确定",out.splitlines()[-2:]==run("::releasetags gd\n").splitlines()[-2:]))
    checks.append(("消融","标签] 关（AIP_NORELEASETAGS=1" in run("::releasetags gd\n",env_extra={"AIP_NORELEASETAGS":"1"})))
    checks.append(("语义不变","对 ， 猫 -[属于]-> 动物" in run("猫 属于 动物 吗\n")))
    ok=sum(1 for _,g in checks if g)
    for n,g in checks: print("  [%s] %s"%("OK" if g else "FAIL",n))
    print("=> 发布标签首跑：%d/%d"%(ok,len(checks))); return 0 if ok==len(checks) else 1
if __name__=="__main__": sys.exit(main())
