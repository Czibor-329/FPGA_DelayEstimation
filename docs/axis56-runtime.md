# Q64 + axis56 固定候选运行时

2026-11-04 的可选候选在原 Q64 64shape 量化响应之后，追加互不重叠的 56 个轴向形状。原 Q64 头文件 SHA256 为 `f43dcb80cd6c46fe9d318a47fc6ae260a2c63ff61eb236690c6865bc91318b65`，本次未改动；已冻结 DIRECT/Q64 二进制和 ZIP 也未改动。

生产入口是 `RING_ENDPOINT_AXIS_LAZY56`，编译时同时要求 `RING_ENDPOINT_ENVELOPE` 与 `RING_ENDPOINT_ENVELOPE_Q64`。新实现为 `src/components/endpoint/axis_lazy56_runtime.hpp`，`estimate.cpp` 只增加构造、日志与最终结果上的一次 delta 累加。当前实验包含已经通过回归的 CSV 两列快路和 DIRECT 三个宏，非 PGO。

## 固定合同

形状按横轴 x=-12..12、再纵轴 y=-24..24 的顺序，去掉零和 Q64 已有轴形状：横向绝对长度 1/2/4/10、纵向 1/2/4/12。完整顺序及使用记录在 `build/experiments/endpoint-axis-lazy56-v1/contract.json`，SHA `e38187459515ba79d54596698c38fcbf555901debc17ce02708ca952fee758fc`。固定集合不按标签删减。

构造时从架构静态 Arc 顺序展平 `First[208][26]`、`Last[288][24]`，padding port=-1；有效项分别总计 3968/5824。源候选端口是 net_to 后的 srcmap，目标候选端口是 net_from 前驱的 dstmap，target type 仍为 forward k。所有 `(shape,type,changed)` 子点偏移提前计算；changed 水平位移另减 `14*sign(net_dx)`，域检查为 |child x|、|child y|≤36。

直接复用永久 packed C，中心点已包括 direct alternative。对每个 `(shape,sp,tp)` 验证两端普通候选 min 都等于同一原 C；任意不等即拒绝完整 56shape。winner 为一个字节，低四位 source type、高四位 target type，严格 `<` 更新保留首次达到 min 的静态扫描顺序。生产不载入原型 109MB probe，不创建第二份 C，也不在查询时遍历架构邻接、递归或扩展多 hop。

查询门为 valid、非同 pin、固定 56shape、actual dx/dy 等于归一 dx/dy、且 geo 等于端点净 gap（因此排除包含 raw normalization extra 的 geo_excess）。q=`(dx<0)|((dy<0)<<1)`，零轴视正；源/目标原类索引为 q/q+4，使用完整原类的 valid/change/reduced_fee，不能用 median 的 gated 类。

若普通 winner 对应类型仍有效、unchanged、fee=0，则该侧真实候选 min≤0，正部必为零。两侧均获证时不读取 C。否则只读固定数组，计算 `arc_cost + C(child) - C(original) + reduced_fee`；任一候选≤0即可结束该侧，否则取完整 min。所有运算保留有符号 i32；空侧返回 0，最终 delta=`max(0,S,T)`，加到现有完成 median/forest/Q64 的结果上。SIMD 预筛使用 y<25，而不是 Q64 的 y<17；标量尾和 checksum 同步累加。

## 内存与证据

| 新增持久部分 | 字节 |
| --- | ---: |
| winner 56×208×288 | 3,354,624 |
| 5532 原类 fee[16]+change | 188,088 |
| 固定 First/Last 数组 | 73,920 |
| child/root 点偏移 | 7,392 |
| 合计 | 3,624,024 |

`tests/endpoint_axis56_equivalence.cpp` 与 `tools/build_axis56_runtime.py` 的证据在 `build/experiments/endpoint-runtime-axis56/manifest.json`：全部 3,354,624 winner 字节与冻结原型相同；普通 min=C 校验同样覆盖全部行；88,512 个原类 fee/valid 字段和 change mask 与 features2 相同；61,613 条原型记录的双端响应、delta、证书与候选读取数逐值一致，并由独立完整静态数组 oracle 核对。另有 28,672 门控/尾部查询及空侧、fee1、零证书测试。实际原型记录负侧数为 0；合成的单 horizontal type changed+fee0 profile 找到负 min 并验证早停，不能把该合成覆盖算成准确度证据。

测试进程监控 RSS 1,258,049,536B，线程 1；该测试只构造 C，不能代替生产 RSS。生产实验二进制 SHA 为 `77bf8c4f2d6088bbb92ce8b0d261f18e96cd3d3cc679172649661bedbe1310e4`，路径 `build/experiments/endpoint-runtime-axis56/bin/estimate`。新头 SHA `5a4f71790e68979442909c6bde6d8fb67735505248aa192dd83415bddb9b44a0`，estimate SHA `7ccae52275ce6415e10ee719d518a8b87a714f7ca650f92bdf53d897ca1639e8`。

## 原生 CLI 开发验证

`tools/validate_axis56_runtime.py` 只用 `-in/-out` 调用相邻资产布局中的候选，冻结 evaluator SHA 为 `b4ad2c656b492546a49dcf8110c9411a20f29d4f5263c87f30998c376566561f`。四份独立 expected manifest SHA 为 `192926d6ac57a1a013cd03053b90db6113f5ae5b8d4d3a534f58a6a5883f387c`。每份完整输出均通过 SHA 和逐字节比较；证据在 `build/eval/endpoint-runtime-axis56-development/manifest.json` 及 `runs/summary.json`。

| 数据 | 行数 | 准确度 | 完整进程 CPU 秒 | 监控峰值 RSS 字节 |
| --- | ---: | ---: | ---: | ---: |
| M1M | 1,000,000 | 98.76706782958958 | 6.548025 | 1,957,036,032 |
| C1M | 1,000,000 | 98.57560313655344 | 6.786850 | 1,957,052,416 |
| U1M 两列请求 | 1,000,000 | 99.3662579555603 | 6.734215 | 1,957,048,320 |
| F62-200K | 200,000 | 95.17382625287233 | 6.587090 | 1,957,040,128 |

全部采样线程 1，最大 RSS 距 2e9 余 42,947,584B。新增 axis 构造 CPU 分别为 0.178987550/0.188452088/0.188075074/0.192075469 秒。F62 输出与原 Q64 逐字节不变。M/C/U 的输出分别为 SHA `6e0663099287f5b0c899b16fc649dbbee276afda42f1def197cc4bb7718ad422`、`ac487a29810a03a1aaef5a37dbb4c3fcb56ab019e5b6ac5793de0b9b2125c0b4`、`de4cb64f119be289235da65dffb1b8dac1f625cfde110b1c8749964b2225d7d6`。

这些数据此前已参与开发，C1B 暴露的轴向失分也参与了形状域动机，不能称盲测。标签不进入表值、winner 构造或推理。上述运行与其他授权任务并行，只用于数值等价、原生调用和资源约束；没有进行大输入或交错速度比较，不能外推平台分、72秒达标或稳定速度优势。当前未为 axis56 构建 PGO、未生成新 ZIP，后续规模验收由主任务安排。
