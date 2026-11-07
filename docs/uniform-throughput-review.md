# 均匀热路径：只读架构审查

2026-11-04，审查仅覆盖精简仓库。没有新增模型、修改生产代码、编译或运行计时。root的U500M五次实际I/O窗口保持独占。第一DIRECT包平台100M目前仅有两条可见CPU结果16.778s、14.544s，均值15.661s；其余运行和启动/查询拆分不可见。这不是1B实测，不能据此承诺72s或时间分96。

## 哪些主表读取已经按域排除

`derive.hpp`把每条query的主地址选成V、core36或ring之一；`site-pipeline.hpp::evaluate8`只对这个合并地址做一次主gather。角落没有同时再读V；ring也没有再读core。H仅在非corner/ring且abs(dy)≤48时给非零地址，求值用hmask抑制其他lane。far pair-cost小表也按far mask读取。

因此，不能通过“近场不需要V”再省掉一次实际V读取，当前已经做到。也没有现成的无标签证明允许在任意有效远场query省掉唯一V描述符或有H地址时省掉H：H的max与森林lift特征都依赖它。要删除这些读取，需另建可证明等价的支配证书，其额外表和查询成本尚未论证。

`derive.hpp`源码同时形成V/H/C/ring候选地址；其中`si`、`hasslope`等局部未被最终结果使用，优化器可消除，不能按未优化源码算运行工作。对其他地址公式进行按lane分支并不能让SIMD只计算部分lane；整组分支是否有利要看组率和真实汇编。

既有uniform01前1M诊断的执行分区为：V-only 828,880行、V+H 79,992行、core36 70,045行、ring 21,083行。这是此前已生成的摘要，未新扫大数据。这里只用于定位可能的冗余，不作为平台性能计数器。

## 第一候选：保留归一化时已有的位置分量

归一化`topology.hpp`已在寄存器中得到normalized source x和target x，随后写成`site=x+120*y`。`forest_lut_fast.hpp::direct_key8`又从两个site各调用一次`fast_div120`恢复x，再求min/max。`fast_div120`每次用两次`vpmuludq`及多次移位、合并；这是确定的跨阶段重复计算。

可以只增加一个batch字段，保存原key的位置加权分量：

```text
minimum = min(normalized_source_x, normalized_target_x)
maximum = max(normalized_source_x, normalized_target_x)
p = 288*(maximum>75) + 288*(maximum>84)
    + 576*(minimum>82) + 288*(minimum>88)
if invalid or zero: p = 0
```

DIRECT只替换原position分量，其他key项与feature0/1不mask的语义不变。scalar尾部用`valid && !zero`同公式；原scalar特征构造可继续作独立oracle。由于位置阈值属于固定LUT合同，应保留model fingerprint/static assert，防止换模型后误用。

最小验证为全部120×120个normalized x组合与active/inactive状态，再覆盖batch尾部、invalid、zero及最终CSV等价。它不需要标签训练，也不依赖L120是否启用。需要检查生成汇编确认新batch存取与归一化阶段寄存器压力没有吞掉收益；源码少一次除法不能自动等于运行更快。

## 第二候选先计数：无H整组跳过

`evaluate8`即使8个hmask全0，仍执行masked gather、H字段解码和两条直线公式，再把lift置0并忽略hp。可设lift默认0，仅在hmask非空时执行该段；混合组维持原SIMD公式。

但不能仅凭H行占8%就直接实施。在独立均匀lane的近似下，全8无H概率约51.3%，恰接近难预测分支的最大熵。分支错预测可能抵消少算H的收益。当前最小下一步只是记录真实组率：按原`active && ho>0`形成8bit mask，记录每组popcount的0..8直方图，标量尾另计。不要只测ho，因为zero/invalid必须沿用原active语义；不要把带计数器的运行当正式基准。

## 备忘：32项pair-cost可放寄存器查表

`family_direct::pair_costs`为32个定值（2种y符号×16种pair）；实际费用在125..135。每个pair可无损编码为一字节`(cost1-125) | ((cost2-125)<<4)`，32字节装入一个YMM。给定原index：

```text
word = permute8x32(packed_8_words, index >> 2)
code = (word >> (8*(index & 3))) & 255
cost1 = 125 + (code & 15)
cost2 = 125 + (code >> 4)
```

这样可用寄存器permute/variable shift替换一个依赖主V描述符的L1 gather。但增加ALU和寄存器压力，不能从指令条数判断净收益；先穷举所有32项，包括pair10..15的fallback，再检查corner/zero中间mask语义与最终结果。runtime目前先保留此备忘，不与L120集成混在一起。

## 预取与计时边界

当前代码先生成整个256行batch的地址，再为全部行预取，然后每8行消费。已删除的`s`预取只是arena+0/4，不能重复算作尚待收益。H=0与median sentinel仍发出冗余预取，但逐行加分支也可能更贵。runtime已登记唯一固定lead32的滚动预取A/B，不广扫距离；本审查不再提出另一个参数搜索。

这些是不同机制、应分别验证的候选。应先隔离现有CSV快入口，再独立测位置分量复用；其他项目由阶段耗时、组率和实际平台100M反馈决定。L120用于释放量化向量及启动工作，但其精确query响应不是Q64等价，应独立验准确度。所有报告同时列实际时间或明确“尚无同包实测”，不以离线原型CPU或内存减少推算时间分。
