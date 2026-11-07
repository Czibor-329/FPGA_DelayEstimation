# FIT 与 L120-FIT 固定模型对照

最终收敛为两个清楚的模型：FIT 使用原 DIRECT 加冻结 U50M LUT；L120-FIT 在同一 FIT 上加精确 L120 端点修正。两个模型均不启用 CSV fast、position carry 或 lead32 prefetch。拟合表完全相同，没有重新训练、删键或按这些结果选择子集。

下表是已有开发样本的离线 expected 结果。每个模型/样本只合成一次；没有运行新的估计器。生产包实际 CPU、RSS、ZIP 和平台结果需由各自最终包的验证提供。

| 数据 | 原 DIRECT | FIT | L120-FIT |
| --- | ---: | ---: | ---: |
| 机制均衡 1M | 98.2660057103 | 98.2758172047 | 98.7848947881 |
| 坐标均衡 1M | 98.4304352065 | 98.4345842119 | 98.5814329063 |
| uniform01 前 1M | 99.3640038188 | 99.3717203339 | 99.3739999088 |
| family62 全 200k | 85.2509084474 | 85.2509084474 | 95.2715672851 |

FIT 对机制/坐标/uniform 的严格绝对误差改善行分别为 45,228 / 62,470 / 109,499，伤害行为 36,590 / 51,801 / 90,308；原 exact 伤害为 10,818 / 14,793 / 29,794，新高估为 8,338 / 12,296 / 25,856。family62 不改变。L120-FIT 的全部伤害计数在这些样本上相同，L120 额外修复的行与 LUT 改变行没有交叠；不能外推为全域不重叠或无害证明。

FIT 公式只有 `active ? max(0, plus_median + fitted_lut[key]) : old_DIRECT`，其中 active 为 valid 且非 zero。`tools/experiments/prepare_fit_expected.py` 从既有 compact v2 读取 key、plus_median 和 flags，以独立 72 列诊断重新计算核对，再要求旧 LUT 在每个 active 行精确还原原 DIRECT baseline。它逐行核对 gold/baseline 的 From/To、六 raw ID、预测值和 query-order SHA；Q64 expected manifest 仅用作旧输入身份登记，Q64/L120 增量不参与 FIT 预测。末尾检查所有输入和 helper 的 size/mtime_ns/ctime_ns 不变，并重新哈希工具。

FIT expected 目录为 `build/experiments/lut-U50M-fit-only-v1/`，manifest SHA：

```text
b33e2c4dca5cd9611c8d7d5663c64ccd10f1e028d809e2849469127e9f52da09
```

| FIT expected CSV | SHA256 |
| --- | --- |
| `mechanism-balanced1m.expected.csv` | `a70a793bfc344ac78ccce07454f8bdb51a68b0726e5c3448b12889668d2309ac` |
| `coordinate-balanced1m.expected.csv` | `d27452fa8b135f10f41d26642fef09cd2471d52a87560b2027c2986cbbdb73fc` |
| `uniform01-1m.expected.csv` | `951ef48dd97cbca8fdbcffd6c9af1bed12bd66bf5c16dbc9f1cd819d8f92095b` |
| `family62-full200k.expected.csv` | `fe899b468ed9de253dd5cb0ccaa63c4da8c0581e33e43f86f782655a69579b3f` |

L120-FIT 继续使用已冻结 `build/experiments/lut-U50M-l120-joint-v1/manifest.json`，SHA `e7f628efe43423f37b4ced27ecbab7466221758309b0ebbc610f473aa6853ca8`，没有重新合成。其细节见 `docs/lut-l120-joint-regression.md`。

全部 C/M/U 数据已经暴露；family62 与机制均衡样本有交叠。原 pair hash 的 train/holdout 只能称开发分组，不能据此宣称盲测泛化。这里不计算平台时间分：只有最终 1B 平台实测可用于该分数。
