# tests/v12 — v0.12a 面板（种子集）

当前只冻结了 A2/A3/A6 的可执行种子用例；A1/A4/A5 是占位，跑分器会标 `unsupported`。
完整 30×6 用例在 0.12a 内补齐；holdout 先定哈希再开发。

运行：

```bash
python3 tools/v12panel.py --suite all --split all --out /tmp/v12a.json
```
