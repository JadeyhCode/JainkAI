#!/usr/bin/env python3
"""v0.16a 特征集 3：expr_feats2 + 单位 verifier + 学到的 cue 条件概率。
训练/选择只用 train/dev/val，locked 只验收。"""
import sys
sys.path.insert(0,'tools')
import expr_feats2 as f2, expr_units as eu, expr_cue_feats as cf

_MODEL=None

def get_model():
 global _MODEL
 if _MODEL is None:
  try: _MODEL=cf.load_model()
  except Exception: _MODEL=False
 return _MODEL or None

def feats3(q,v,e,n,model=None):
 m=model or get_model()
 out=list(f2.feats2(q,v,e,n))
 out.extend(eu.unit_feats(q,e))
 if m: out.extend(m.feats(q,e,n))
 else: out.extend([0.0]*8)
 return out
