# 固定 U50M LUT 与 L120 联合回归

本轮只将一次拟合后冻结的 72,576 项 LUT 与冻结 L120 合成，未重新训练、删除键、选择形状或修改生产源码。四套既有样本分别只合成、评分一次。它们均为已暴露开发数据，family62 与机制均衡样本有交叠，不能把 3.2M 行称为独立验收集。

对 `active = valid && !zero` 的行，部署顺序固定为：

```text
baseOld = max(0, plus_median + old_lut[key])
endpointL120 = old_L120_prediction - baseOld
new = max(0, plus_median + fitted_lut[key]) + endpointL120
```

inactive 行保持旧 L120 输出。`endpointL120` 逐行要求非负，并与已哈希的 L120 exact-delta 文件相等。新表没有额外键或特征；1895 个键改变，支持阈值、偏移范围和拟合选择规则保持原登记值。

## 实测开发样本结果

伤害按 **int64 绝对误差增大** 计数，另保留官方 tanh 分数改善/伤害计数，不用分数饱和掩盖误差增加。

| 数据 | 原 L120 分数 | 联合分数 | 增量 | 改善行 | 伤害行 | 原 exact 伤害 | 新高估 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 机制均衡 1M | 98.7750832937 | 98.7848947881 | +0.0098114944 | 45,228 | 36,590 | 10,818 | 8,338 |
| 坐标均衡 1M | 98.5772839008 | 98.5814329063 | +0.0041490054 | 62,470 | 51,801 | 14,793 | 12,296 |
| uniform01 前 1M | 99.3662833937 | 99.3739999088 | +0.0077165151 | 109,499 | 90,308 | 29,794 | 25,856 |
| family62 全 200k | 95.2715672851 | 95.2715672851 | 0 | 0 | 0 | 0 | 0 |

原固定 pair hash 的开发留出增量分别为机制 `+0.0094690299`、坐标 `+0.0051664093`、uniform `+0.0071710059`、family62 `0`。这些分组只用于报告，没有用于选择键。统一正收益并不等于逐行无害；特别是 uniform 的 exact 行数由 529,507 降到 521,864。

四套样本中，L120 正增量行与 LUT 实际改变预测的行交集均为零。因此本轮联合后的 LUT 增益及伤害计数恰好等于此前 Q64 下的拟合回归；这只是这些已检查样本的事实，不宣称整个键域与 L120 永远不重叠。工具也独立重现了冻结 Q64 拟合结果，检查公式一致性。

## 身份与预期输出

`tools/experiments/combine_lut_l120_expected.py` 逐行同时核对 gold、冻结 baseline、L120 expected、Q64 CSV 的 From/To 和顺序，并将 compact v2 六个 raw u16 字段独立解码对到请求。72 列诊断重新计算 key、plus_median、有效/zero 门与 pair split；旧 LUT 对 active 行须还原冻结 final。所有依赖输入均先验证 SHA/字节数，已有完整字段 crosscheck 的输入身份也必须吻合。

输出目录：`build/experiments/lut-U50M-l120-joint-v1/`。

| 文件 | SHA256 |
| --- | --- |
| `manifest.json` | `e7f628efe43423f37b4ced27ecbab7466221758309b0ebbc610f473aa6853ca8` |
| `mechanism-balanced1m.expected.csv` | `0c59efd3df3abac09e41f15ff03d836f5a5956ba0f3be4efb3250c8a4c6af36a` |
| `coordinate-balanced1m.expected.csv` | `bad2e990d88fdb5ac464f929b9d37d7d6623c0c5b0911d886164d7c245a96935` |
| `uniform01-1m.expected.csv` | `6b4a00f020c02bf08f6539fe045f72efff50f627414b28b18b491613ab059b3c` |
| `family62-full200k.expected.csv` | `0f8ff4fc36251084751b573ea36335184a33d73d4086ddb389ce65a6f07e42a1` |
| `input-closure.json` | `e7efd3d9afa3dd670d229cead5ee9d592f7e85ae7dc707b18bae2cd205caa0c6` |

拟合表 `build/experiments/lut-support-U50M-v1/fitted_lut.i8` SHA 为 `958eeeeeb63b6098c03974a8d92ce904cdcc169ce69b609bf3de54f34b8b6df5`。原拟合 manifest SHA 为 `ecacb90d275694ebb0177c0675904e42d7949a4d404c1f1d2b7a158ce1526d38`，L120 expected manifest SHA 为 `5c54ed56cc42a81233f189a6d1ec7cb460f634f32a91bacd48db90ee23504345`。

独立 `close_joint_lut_inputs.py` 在合成后核对 43 项已记录输入/工具的 size、mtime_ns、ctime_ns 全部保持原值，并再次哈希合成工具。helper 的 SHA 只在 closure 时登记，明确不冒称运行前后均已固定。审计者只读复核了公式、逐行身份和严格伤害口径，没有修改已通过的原 manifest。

## 晋升边界

这是一次新准确度模型候选，不能称原 forest 等价。尚未完成生产 binary 与上述四份 CSV 的逐字节比较，也没有该联合包的实际 CPU、峰 RSS、ZIP 或平台结果。原表与拟合表长度相同意味着无需新增键/查表的结构成本，但不能用此替代同包性能和资源验收。只报实际 CPU 或同输入 speedup；平台时间分仍须等待 1B 实测。原 Q64、L120 和第一平台 ZIP 均保留不变。

## 生产 adapter 静态准备

新增 `src/components/forest/forest_lut_support_u50m.hpp` 是冻结 `fitted_lut_support.hpp` 的逐字节副本，保留 `fitted_lut_support` namespace。新增 `forest_lut_support_adapter.hpp` 把原 `forest_lut_table.hpp` namespace 重命名为 `compact_forest4_lut_base_identity`，仅复用原模型 fingerprint 函数/常量，再以 using 声明把新 TABLE 暴露给现有 `compact_forest4_lut` 接口。这个 using 声明既不复制数组，也不引入指针间接查表。

原 MODEL_FINGERPRINT 只绑定 key/base model，不代表新表与原四树等价；adapter 显式标明 `EQUIVALENT_TO_ORIGINAL_FOREST=false`，并独立校验全部新表字节的 constexpr FNV64。原 TABLE 没有运行时引用；最终优化 binary 仍应检查符号/section，确认旧表不额外驻留。

选择宏仍使用现有 override，无需修改生产 key/header：

```text
RING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"
```

`tools/experiments/prepare_lut_adapter_audit.py` 已完成静态字节核对：新旧各 72,576 项及三字节 guard 均与其独立 `.i8` 文件一致；新表值域 `[-24,61]`、1895 键改变。最终准备 manifest 为 `build/experiments/lut-u50m-adapter-prepared-v2/manifest.json`，SHA `f11872c43818ee0eb667bb5cb69a7366bf9df417cb41fa8b6595ef0ac7d5c071`。v1 在 fixture 显式补上标准 `<cstdlib>` include 前生成，仅保留准备历史；使用 v2。

`tests/forest_lut_support_equivalence.cpp` 准备比较全部 72,576 个状态的 SIMD key、带符号 byte gather 和 scalar 尾部，并核对三 guard、64B 对齐、原模型身份正反例和单数组 alias。它与独立 raw fitted 表比较，明确不与旧四树输出强求相同。当前尚未编译/执行；下列命令登记给主任务释放窗口后使用：

```sh
g++ -O3 -std=c++17 -mavx2 -mtune=alderlake -I. \
  tests/forest_lut_support_equivalence.cpp \
  -o build/experiments/lut-u50m-adapter-prepared-v2/fixture
build/experiments/lut-u50m-adapter-prepared-v2/fixture \
  build/experiments/lut-support-U50M-v1/fitted_lut.i8 \
  build/experiments/lut-support-U50M-v1/old_lut.i8
nm -S -C build/experiments/lut-u50m-adapter-prepared-v2/fixture
```

优化 fixture 的符号应含唯一的 `fitted_lut_support::TABLE`（72,579B），不含 `compact_forest4_lut_base_identity::TABLE`。另用 `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer` 构建 fixture 检查末端 gather；这些仍未执行。P/R 已冻结源码依赖未改变。本轮没有单独合成不含 L120 的新 CSV；最终组合已有四份 joint expected，无需重算。
