#!/usr/bin/env python3
"""v0.29 过了 50% 后开始问为什么：对 memory 节点生成 why 问题；无证据标 needs_evidence。"""
import argparse,json,sys
ap=argparse.ArgumentParser(); ap.add_argument('mem',nargs='?',default='/mnt/models/v19/locked_memory.jsonl'); ap.add_argument('--out',default='/mnt/models/v19/why_questions.jsonl'); a=ap.parse_args()
n=0; need=0; out=open(a.out,'w')
for l in open(a.mem):
 d=json.loads(l); q=d['q']; ans=d['a']; n+=1
 # 没有验证步骤：只生成为什么问题，不编造理由
 out.write(json.dumps({'q':q,'answer':ans,'why':f'为什么答案是 {ans}？依据哪些数量关系？','status':'needs_evidence','source':'memory'},ensure_ascii=False)+'\n'); need+=1
out.close(); print(json.dumps({'memory':n,'why_questions':need,'status':'needs_evidence'}))
