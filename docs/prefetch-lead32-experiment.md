# 固定 lead32 预取候选 R

R 仅在 CSV-only 的原 DIRECT 模型上启用 `RING_PREFETCH_LEAD32`。宏默认关闭；POSITION、L120、其他 endpoint 和拟合 LUT 宏均关闭。距离固定为 32 行，不扫描距离、批长或 locality。

所有地址仍先按原顺序派生。候选预热 `[0,min(n,32))`，每个完整 8 行向量求值前预取 `[i+32,min(n,i+40))`。不足 8 行的尾部已被预热或前面的推进覆盖，原标量求值代码未改。预取保持原 correction source/target、V/C/ring、H 地址和 `(read, locality=3)`；注册 R 保留 `RING_NO_SHIFT_PREFETCH`。没有模型值或地址筛选变化，也没有额外持久数组。

独立 fixture 使用 fd35c105bfd479538ff7d0740fdf2477f26b7a02 的冻结 `site-pipeline.hpp` 作为原求值 oracle，比较 n=0..512。O2 和 ASan/UBSan 各一次均通过：513 个批长、131328 调度行恰一次且逻辑有界、129536 向量值及 checksum 一致、1792 尾值未写；输入和模型存储逐字节不变。记录在 `build/experiments/prefetch-lead32-v1/manifest.json`，复现工具是 `tools/build_prefetch_lead32_audit.py`（已有目录拒绝覆盖）。该测试为合成内存/整数等价测试，不是吞吐评测。

P/R 共享源码统一提交冻结后，R 使用 `build/pgo/csv-prefetch32-01`，基础编译 flags 和 U1M 两列 request + public 的各一次 PGO 训练沿用 CSV-only。PGO 训练仅属构建，不作准确度或性能验证。最终包经 ZIP/资产/source/PGO 身份及安全解包检查后，首次 U100M 原生运行一次，并严格要求完整输出 SHA 与 DIRECT 一致；不额外重复 U1M native 或 U100M。

是否加速仍待真实 I/O 单次观测与平台验证。历史 DIRECT 与当前候选时段不同，不称同步配对。没有实际对应 1B 平台记录时，平台时间分为空。
