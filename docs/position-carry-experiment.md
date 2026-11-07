# DIRECT位置分量复用：静态候选合同

本候选只消除跨阶段重复计算，严格要求预测输出逐字节不变，不涉及标签、拟合、资产值或形状扩展。最新状态为 **correctness_passed**：2026-11-04 21:21，off/on/ASan+UBSan三配置及缺DIRECT负编译fixture全部通过；性能尚未实测。以下静态合同保留作为预注册记录。

L120基线commit为`fd35c105bfd479538ff7d0740fdf2477f26b7a02`。隔离证明在`build/experiments/direct-position-audit-v1/manifest.json`，每配置比较238,032个key、27,347行归一化（8,955 invalid、3,961 zero）；完整依赖源码归档`source-bundle.zip`，SHA256 `43f4fdc0e72f69910f9cc68671dbb6741393c432af2e05ae7464481eff02868c`。root在验证原shared SHA不变后，将已验证快照的3个header逐字节接入共享src，宏默认关闭。L120旧binary/ZIP不变。后续新PGO P只开CSV+position，不混入L120、prefetch或LUT拟合。

## 唯一开关和数据流

宏为`RING_FOREST_LUT_POSITION_CARRY`，必须同时启用`RING_FOREST_LUT_DIRECT`；单独启用会编译报错。默认关闭。隔离补丁只涉及：

1. 新增`src/components/endpoint/forest_position_carry.hpp`，给出标量和八lane同一位置映射。
2. `topology.hpp`的Batch在宏开启时增加一个32字节对齐的`int forest_position[512]`，共2048B；归一化已得到ax/bx时保存位置分量，标量normalize尾部也填同一字段。
3. `forest_lut_fast.hpp`的DIRECT宏分支加载这个分量，跳过两端site除120及重复min/max/位置比较。旧`key8_values`和`rounded_scalar`保持原实现，作为独立key/尾部oracle。

令归一化后的源、目标x为a和b，定义：

```text
P(a,b) = 288*[max(a,b)>75] + 288*[max(a,b)>84]
       + 576*[min(a,b)>82] + 288*[min(a,b)>88]
```

carry保存原始P，不在归一化阶段重复做有效性判断。DIRECT消费者沿用原来的active=`valid!=0 && zero==0`，最终取`active ? carry : 0`。这是有意的细节：zero或invalid标量行的原始carry可以非零，消费者必须屏蔽；不能把“carry原始值全为0”写进不成立的测试或未来实现。

## 等价证明

合法归一化site为`x+120*y`，0≤x<120、0≤y<550。原DIRECT在active时以精确整数除120恢复x，所以新旧P完全相等；与原dy、dx是否经compression处理无关，因为P使用实际归一化端点坐标。

inactive时，原逻辑先将两个site清零，再恢复x=0，故位置分量为P(0,0)=0。新逻辑屏蔽整个carry也得到0。原feature0/1依旧不mask；slope inactive=-1；其余key项沿用原实现。这里没有更改这些字段的mask顺序。

key的其他八个维度、混合进制权重、表值、取整规则完全不变。因此先证明position相等，再比较完整整数key，随后相同key必读同一表值。原模型fingerprint检查保留；在未来变更键布局时，carry权重必须跟随重新验证，不能只因为模型仍有min/max字段就复用。

生产最后不足8条的forest求值仍走原`rounded_scalar`和原特征构造，没有改用新的scalar快捷key。归一化标量尾部仍填carry，以支持归一化结果以后被重新分组的场景。输出顺序、checksum和invalid/zero最终行为不改。

## 已准备、尚未运行的验证

`tests/position_carry_equivalence.cpp`在一个进程用独立namespace装入冻结原header与隔离候选header，比较以下合同：

- 全部120×120=14,400个有序x坐标对；5种valid/zero状态，包括valid=1与valid=-1，zero=-1与非零1。检查标量公式、SIMD carry、原DIRECT key、新DIRECT key、原四树与标量LUT输出。
- 全部66,000个site ID，检查旧`fast_div120`等于整数除法，以及带不同y和对端site时完整key不变。结合全x对证明独立坐标域，而非宣称穷举了66,000²个site对。
- 穷举全部72,576个混合进制状态，要求新旧DIRECT key都等于枚举index，再比较原四树最终整数输出。
- 双Topology对全部496个raw端口的两种角色及board、gap、block边界坐标进行固定组合比较；逐字段检查原Batch所有512项，包括未写尾部。这个测试只使用已有确定性归一化，不执行路径搜索。
- batch长度0..17、31/32/33、247..257、263、511以及完整512，覆盖所有0..7余数、归一化向量和标量尾；carry尾部canary不能被写坏。实际invalid与zero计数必须非零。
- 原标量forest尾部仍与四树oracle比较；最后不足8条复制到补齐为inactive的8lane fixture中，再检查DIRECT屏蔽语义。

测试应分别在宏关闭、宏开启以及ASan+UBSan三配置执行；宏单独启用的负编译fixture应拒绝。当前**这些检查均未运行**，不能报告passed。

隔离快照只复制修改的header。后续轻量测试可从仓库根目录按以下命令解析未改依赖；命令仅登记，未执行：

```sh
g++ -O3 -std=c++17 -mavx2 -mtune=alderlake \
  -I. -Isrc/components/endpoint -Isrc/ring/runtime \
  -DRING_FOREST_LUT_DIRECT -DRING_FOREST_LUT_POSITION_CARRY \
  build/experiments/direct-position-v1/tests/position_carry_equivalence.cpp \
  -o build/experiments/direct-position-v1/position-on
```

关闭配置只去掉`-DRING_FOREST_LUT_POSITION_CARRY`。sanitizer配置替换优化为`-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer`。测试依赖也要由正式构建器记录hash，隔离header不是全部仓库依赖的封闭副本。

## 下一阶段独立A/B

只有root释放native窗口且静态审查通过后，runtime才在独立源码快照接入补丁。先完成上述小验证，再对同一固定准确度模型、相同CSV宏、同编译器和同PGO训练输入分别构建开/关两版；不得将CSV、L120、prefetch和position变更合并后归因于position。

默认宏关闭时Batch尺寸及代码语义不变；开启仅增加2048B batch载荷，没有新模型资产。实际二进制、ZIP、峰RSS和寄存器spill仍需测量。应检查汇编确认DIRECT路径确实去掉两次fast_div120，而新字段存取和归一化寄存器压力没有造成更大的开销。

最后以完整CSV字节一致性、同包实际输入输出比较和可用的平台100M回执判断是否晋升。按用户最新要求，每个candidate/dataset只运行一次，不再规划5次重复或多轮交错；已有结果保留。这里只报实际CPU和同输入speedup，平台100M约12s是筛选参考，不能套1B计分公式；平台时间分须等待1B实际运行。当前没有同包耗时或平台时间分改善结论。
