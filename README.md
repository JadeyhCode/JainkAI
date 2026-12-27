# TlndbCompleter

白箱、C11 单二进制的图原生 AI 实验体：文字先落到空符号，再连意义符号；推理、学习、自省与适配器围绕同一张图，不靠神经网络权重。

> v0.10 / v0.11 已封存，**不计划开源发布**。见 [SEALED.md](SEALED.md)。

## 当前状态

- 冻结门禁：hidden 328/328、capbench PASS、**403 套全绿**（`988cba6`）
- 当前提交：`d7fdce0`；封存 tag：`sealed-v0.10-v0.11`（本地）
- 内部版本：`AIP_VERSION = "0.17a"`（阶段版本；未对外发布，Release 仅在 b 阶段）
- 规模：约 1287 节点、41198 边；25M 压测 p95=1.467us/512MB；2.5B 推到 v0.12
- 目录：118 个 `.h/.c`、403 套测试、15 篇当前文档

## 构建与运行

```bash
cd /home/jadeth/CLionProjects/TlndbCompleter
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o build_aip main.c -lm
./build_aip --model model.bin
```

## 验收

```bash
python3 tools/gate.py --suite   # 冻结 worktree 内跑
sh tests/selfcheck.sh
```

门禁不得在开发树阻塞执行；先提交，再在 `/tmp/xg-gate-<sha>` 里跑。

## 关键文档

- [项目全景](docs/项目全景.md)
- [交接文档](docs/交接文档.md)
- [长程规划](docs/长程规划-0.10a及以后.md)
- [局限总表](docs/局限总表.md)
- [封存说明](docs/封存-v0.10-v0.11.md)

## 许可

保留所有权利；未附开源许可证。`LICENSE` 是 source-available 文本，不是开源许可。
