# 逐行 frozen reference 比较

2026-11-04。评测工具扩展，不修改估计器或任何已冻结提交包。本次只运行小CSV与mock，没有执行U500M、C1B或M100M推理。

统一代号：U500M为指定uniform完整500M综合验收；C1B为coordinate完整1B；M100M为500机制实验完整100M；F62-200K属于M100M，不是独立第四集。U1M/C1M/M1M均为抽样。用户已授权U/C/M用于优化；报告须记录开发与验收重叠，不能把历史自设holdout当作用户限制。

## 新调用与二进制

旧 `score golden.csv output.csv` 完全兼容。新增 `score golden.csv output.csv reference.csv`；三份CSV都要求 `From,To,delay`，逐行请求字段、顺序、数量和非负整数格式必须一致。实际与reference不能多行或少行。每条预测的官方分数只计算一次，再复用到全局、分桶和分组；reference另计算一次。

独立新构建，三个输入流各有1MiB缓冲：

| 数据 | scorer | SHA256 |
| --- | --- | --- |
| M100M，每坐标组25,000行 | `build/tools/reference-group25000-v1/score` | `4ba52d52690aaa9ae9a4f8dd2ffce7b9f6d9ed71e3f70351432db5eca73833a2` |
| C1B，每坐标组40,000行 | `build/tools/reference-group40000-v1/score` | `f464122d45d0534cb231d67d7226181aae4ba12ffa706c3fd78f975f519b85c4` |

两个目录的manifest记录源码、构建命令和小测试。原 `build/bin/score` 未修改，SHA仍为 `2c6adf28f41a52b58a5d0ea432a664450011e4a0a1f7c644c32c42f8b40c643b`。

在已有 `tools/evaluate.py` 单输入调用上增加以下选项即可：

```text
M100M:
--scorer build/tools/reference-group25000-v1/score
--reference-output build/eval/frozen-mechanism-full100m/0001-r01.csv

C1B:
--scorer build/tools/reference-group40000-v1/score
--reference-output build/eval/direct-native-coordinate-full1b/0001-r01.csv
```

`--reference-output` 只允许一个 `--input`，不允许manifest模式，也明确拒绝 `--reuse-identical-score`。可同时使用两列request的 `--golden`、`--native-invocation`、`--package` 和 `--retain-outputs first`。reference只交给估计器退出后的scorer，不传给估计器；完整输出仍先真实落盘，其I/O在估计器计时内。

reference的路径、字节数、SHA和dev/ino/size/mtime/ctime/nlink会绑定到summary及逐run评分身份。开始评分前及评分后检查身份，最终再次完整SHA和stat核验；改变时拒绝通过。它加入拒删保护。reference模式每次重复都完整评分，不能用输出相同绕过reference验证。

## 输出口径

顶层 `comparison` 和每个 `fixed_row_groups[i].comparison` 包含：

- `improved_absolute_error / harmed_absolute_error / equal_absolute_error`：比较 `abs(pred-gold)` 与 `abs(reference-gold)`，整数误差精确比较。
- `official_score_improved / official_score_harmed / official_score_equal`：比较本行实际计算的double tanh分数。tanh饱和或gold=0时，误差不同也可能分数相同，不能混用上组计数。
- `reference`：reference的rows/score_sum/accuracy/MAE/bias/exact/under/over；`score_delta_sum` 为逐行候选分数减reference分数之和，`accuracy_delta=100*score_delta_sum/rows`。
- `original_exact_harmed`：reference等于gold，而候选不等于gold。
- `new_overestimate`：reference不超过gold，而候选超过gold。
- `prediction_lowered / prediction_raised / prediction_unchanged`：只比较预测数值；降低并不自动代表改善。

无reference的所有旧全局字段和分组字段保持原格式。所有改善/伤害计数均是实有行计数，不是独立样本数量或统计显著性。

`tools/summarize_fixed_groups.py` 继续接受旧baseline summary。候选group CSV将comparison展开为普通列，例如 `reference_score_sum`、`score_delta_sum`、`harmed_absolute_error`，不会写入JSON字符串；可用同一metadata的 `group_id` 与baseline对齐。每个dimension内按行数/score_sum加权，分别核对全局与分组比较计数、reference分数及差分。不同dimension是同一批行的不同分区，不能再次相加。

## 小测试证据

- 两个scorer构建manifest：旧三参数所有全局字段与冻结scorer一致；手算tanh含gold=0；边界/末尾部分组；reference错序、缺行、额外行、坏表头、负delay拒绝；tanh饱和时误差改善/伤害与官方score相等分别计数；全局和分组和一致。
- `build/evaluation-audit-selftest/reference-output-4djylfww/selftest.json`：mock估计器，两列request/gold、重复完整评分、retain-first、reference在评分前/期间改变拒绝、同bytes但stat改变拒绝、reference拒删、禁reuse/多输入、CSV展开、合成metadata的各维度精确分区测试。
- `build/evaluation-audit-selftest/score-reuse-cv9_0h0p/selftest.json`：无reference时原score-reuse与retain-first规则回归通过。
- `build/evaluation-audit-selftest/native-pj6lsuyo/selftest.json`：默认与native调用回归通过。

工具自测没有替代候选的完整M100M/C1B逐行比较，也没有把历史frozen预测作为gold。gold仍是独立参数；reference只提供改动前的预测对照。
