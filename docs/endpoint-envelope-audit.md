# 16 类端点 envelope 独立审计

日期：2026-11-04。范围限于精简仓库、`docs/next-accuracy-experiment.md`、现有架构/解码源码、独立原型及已经产出的 gold/预测/原型结果。本审计没有运行路径求解、重新生成 gold、修改生产源码或修改原型。内存和初始化布局由 runtime 审查另行覆盖。

## 审计结论

可以继续验证“固定 16 类静态候选 + 物理端点 valid/fee 向量”的方案，但不能把旧 middle 表直接视作完整的受限候选表，也不能宣称新预测是物理图下界。

本次审计提出的完整 C 子表末端重建 `Tprime` 已由算法原型验证：479,232 个 `(shape,sp,tp)` 的无条件最小值仍全部等于旧 C，却补回原 T 中 3,027,749 个 INF 类型，并降低 279,477 个原有限类型，没有提高任何有限类型。**无条件 min 恒等不能证明按类型限制后的 min 完整。** 严格的 endpoint gate 也不能修复这项信息缺失。后续应以源端 S 和重建目标端 Tprime 为候选；旧 middle 版 T 仅保留作消融。

证据：`build/experiments/endpoint-envelope-v2/manifest.json`。这些是相对于现有近似 C 子项的代数关系，不是对全物理图最短路的重新证明。

## 端口、方向与代价合同

`corner_precision_fast::Reader::source` 输出 `[dx,dy,160个arrival input]`，尚未加入终端 Arc。`corner_expand_fast::source` 对目标 fan-in 做 `min(M[p]+arc(p,target))`，得到 288 个目标值。随后 12-bit 打包是无损表示；它不能恢复此 min 之前已丢失的备选。

三个编号必须分别处理：

- `coredata::indices` 是 160 个 canonical arrival input 的编号，不是 raw 496-port 编号，也不是 target 编号。
- `raw_p = inverse_src[p]`；类型是 `arch::net_type[raw_p]`。这表示**原 forward Net 类型**，source 和 target 都用同一 0..15 类型轴。
- `o = arch::net_from[raw_p]` 是最后一条 Net 的唯一前驱输出端口；访问完整 C 时必须转换为 `coredata::dstmap[o]`，不能直接拿 p 或 raw o 当 target 下标。

本审计逐项解析编译数组验证了全部 160 个 `p→raw_p→net_from→dstmap` 映射有效，且 net 类型均在 0..15。记录在 `build/evaluation-audit-selftest/endpoint-envelope-gold-examples.json`。

物理 profile 必须来自原 `Features::class_ids()`，不能使用会合并零 median 类的 gated ids。`features2.hpp` 的 source_class=45、target_class=46 已分别采用 `sideq=q` 与 `sideq=q+4`；target 的 `reverse=true` 已进入坐标与 reduced fee。**不能再次把 target 类型 k 替换成反向类型。**

一个可直接检查的方向例是 family0 sister5：source `(109,548)`，target `(110,549)`，q=(+,+)。

| 端点 | 应有效 | 应无效 |
| --- | --- | --- |
| source 正向离开 | k8: dy=+1 到549；k15: dx=+10 到119 | k9/10/11: dy=+2/+4/+12 越过549 |
| target 反向找前驱 | k8..11: forward dy>0，前驱位于target下方 | k4..7: forward dy<0，前驱越过549；k0: forward dx=-10，前驱x=120 |

该检查只涉及单条 Net 几何，不需要路径搜索。

## 最后一条 Net 的基础费用为零

这里省略名义 Net 基础费用有源码依据，不能靠猜测：

1. 当前 `data/architecture/SRB_Net.json` 的全部160条只有 `from/to/delta x/delta y`，没有基础delay字段。
2. `src/architecture/topology.hpp::hop` 从 `cost=0` 开始，只加入 block toll 和 `abs(gx差)+abs(gy差)`。
3. 精确 `FieldSolver::SharedGraph` 的本地边费用为 `arc.delay`，另加 `hop.delay`；`generators/shared/fast_oracle.hpp` 的均匀边也仅保存 `a.delay`。

因此当前无gap、无block的平移模型 Net 基础费用 `Nbase[k]=0`。125等数字来自 Arc 组合/模型周期费用，不是需要补加到每条 Net 的基础费用。若将来架构增加独立 Net delay，下面公式须显式加入 `Nbase[k]` 并更新资产与断言。

## Tprime 与源端 S 的完整代数组合

设 C 是**已经完成 terminal min、包括同site直达 Arc 候选**的现有288目标表；d是实际归一化site之间的位移。对每个目标末 Arc 的 input p：

```text
raw_p = inverse_src[p]
o     = net_from[raw_p]
k     = net_type[raw_p]
Tprime[k] = min over that type's terminal fan-ins of
    C(s, d - nominal_net_displacement[k], dstmap[o])
    + Nbase[k] + terminal_arc(p,t)
```

源端对应：

```text
S[k] = min over source Arc -> Net output o of type k of
    source_arc(s,o) + Nbase[k]
    + C(srcmap[net_to[o]], d - nominal_net_displacement[k], t)
```

这两式只枚举架构固定的 Arc 清单，在初始化中组合既有有限 C 项；查询阶段只读固定16项，不应调用 `endpoint_candidates::solve`、physical callback、hop递归或在线子查询。

外层8个shape都非零，所以 source/target不同site；任何实际到达目标的路线都至少有一条 Net。源端无需另外添加“零Net跨site直达”，目标端也不缺“起点已经在最终arrival input”的空路径。**但 child displacement 可以恰好为0**：例如 d=(1,0)、k12=(1,0)。此时必须使用 `min(普通terminal展开, coredata::direct)`，否则漏掉一条Net后的本地直达解。当前原型的85个probe点包含(0,0)，且显式执行了direct min，静态审查正确。

源端遍历完整 `arch::offset[raw_source]..offset[raw_source+1]`，只接受 `net_to[arc.to]>=0`；next_source经srcmap转换并检查在0..159。对于当前固定清单和读取到的 C 子项，这没有额外 top-k 截断或省略选项。但 C 本身是近似、量化的旧模型，不能因此称 S 包含全物理路径。

每侧 slack 应减**各自实际最小值**，再检查与旧C的差。不能默认差为0后直接把旧C相减，产生负slack再转uint16。当前 v1/v2 的 source min 和 v2 的 Tprime min 全部479,232项恰好等于旧C，差异直方图只有0；这是本轮资产/8shape范围内的直接证据。

## 为什么原 middle 的 inactive 不可当作不可达

解码器把原code127作为inactive、重建成30000。精简仓只保留解码/重编码实现，没有找到生产这个 mask 的原始剪枝程序或“全部inactive均真正不可达”的证明。`estimate.cpp` 中一个未参与实际加载的历史 `pruned_none` 默认文件名不能充当证明。

如果旧优化只保证“某 p 不会成为无条件 terminal min”，该 p 在便宜类型失效或加费后仍可能成为最佳备选。只有能够证明剪枝在**每个终端类型内**都保持最小值，或证明被剪元素不可达，才能直接复用旧 M 做受限 envelope。

例如旧全局最小值100属于k0，k1的110被删而保留了200；屏蔽k0后，旧 min 仍通过恒等测试，但受限值会错报200而非110。若k1完全被删则变成empty。端点附近没有block、净geometry正常、change_mask=0，都不能证明“旧剪枝在k1内安全”。

v2 的新增/降低类型统计正是这项问题的可运行代数反例。它证明旧 M 不完整地表达了当前 C 子表能提供的候选；由于 C 本身近似，尚不能仅据此追溯每个旧inactive的物理不可达/剪枝原因。

原型正确地把 `M>=30000` 排除，不将 `30000+Arc` 当成真实替代；空受限集合回退delta=0并计数，不输出INF。未来SIMD同样必须把valid mask与finite mask共同应用，使用无符号饱和加法或先提升int32，防止65535+fee回绕成最小值。

## geometry、重复收费与下界条件

令 `sigma=(dx<0?-1:+1, dy<0?-1:+1)`，零轴取+1，与当前quadrant定义一致；`phi(x,y)=sigma_x*gx[x]+sigma_y*gy[y]`。

- source fee：`hop_cost - (phi(after)-phi(source))`。
- target reverse找到predecessor后：`hop_cost - (phi(target)-phi(predecessor))`。这与原profile的reverse符号相同。

gap的绝对费用不小于任意有向势差，block toll非负，所以valid reduced_fee非负；全路径有向势差望远镜消去。gate内旧预测已经含端点净gap几何费，因此只应加响应差，不再加一次 `hop.delay`、净gap或292。对已规范化端点的额外费用也不能重复收费。

当前diagnostic `geo_excess = n.geo - abs(gx_t-gx_s)-abs(gy_t-gy_s)`，**包含**endpoint规范化产生的extra。评估器要求feature20=0，因此也排除了正extra别名，属于保守gate。未来runtime必须复制这一定义，不能未经登记就改成先减extra而放宽覆盖。feature21只需检查x投影差，是因为当前架构没有垂直crossable block；还应以静态架构合同明确这一点。

双端用 `max(source_response,target_response)`，不相加。同一条短Net可能同时属于第一跳与最后一跳；相加会重复计费。即使首尾不同，两个分别最小化的集合也不一定由同一内部路径同时实现，max不等于联合约束最优值。

若要证明物理下界，至少需要：C对子问题确为物理路径对应的放松下界；所有物理路径都可投影到该名义位移图；未遗漏受限类型；量化没有向上破坏界；被忽略的其他费用非负；使用的是同一baseline。当前没有满足全部条件：QCOR/q2近似、内部block位移跳跃、原mask语义、旧forest残差均构成缺口。`existing_final=C+geo+old_residual` 的正残差尤其不能自动继承 `C+geo` 的假定下界。

因此审计接受的表述是“对现有 C 的固定单端代价响应”，不接受“保证不高估”“必不伤害uniform”或“精确物理端点最短路”。本轮已有零伤害样本只能作为开发观测。

## 可直接复核的 gold 证伪案例

下列均来自 `data/mechanism_100m/data_01.csv` 的既有完整family0，行号不含表头；已逐行核对frozen输出请求字段、端口顺序，并保存数据SHA。它们是诊断/回归见证，不是新的留出样本。详见：

- `build/evaluation-audit-selftest/endpoint-envelope-gold-examples.json`
- `build/evaluation-audit-selftest/endpoint-envelope-v2-witnesses.json`

| 见证 | 请求 | 原行号 | gold | frozen | 已产出v2 max响应预测 |
| --- | --- | ---: | ---: | ---: | ---: |
| 上板边缺项 | `(109,548)/ISEB[4] → (110,549)/ZLE[3]` | 130653 | 641 | 331 | 592 |
| 同port平移控制 | `(86,276)/ISEB[4] → (87,277)/ZLE[3]` | 80653 | 331 | 331 | 331 |
| 18费用差 | `(32,527)/ISWA[3] → (33,528)/ZLS[2]` | 212 | 456 | 438 | 456 |
| 同port普通位置 | `(86,276)/ISWA[3] → (87,277)/ZLS[2]` | 75212 | 438 | 438 | 438 |
| 156费用差 | `(43,535)/ISWA[3] → (44,536)/ZLS[2]` | 150212 | 594 | 438 | 594 |
| 板边原exact保护 | `(109,548)/ISWA[3] → (110,549)/A_H4` | 125001 | 188 | 188 | 188 |

第一见证的其余7姐妹全部gold=frozen=331；v2只在板边增加261，仍低估49，直接证明“已改善”不等于“已精确修复”。第二组port在8姐妹的gold为 `[456,438,438,438,438,594,594,438]`，v2逐项匹配，修正分别为 `[18,0,0,0,0,156,156,0]`。全8处 `ISWA[3]→A_H4` 均为188，任何非零修正都会产生可立即定位的新伤害。这些数字不构成对实际经过某条路径的证明。

## 验证设计与继续推进条件

1. 保持模型恒等检查与gold准确度检查分离：原C/T/Tprime/S无条件min、每类型新增/降低、有效/空响应、无约束零fee归零、同site child direct，都单独报告。
2. 分别报告 source-only、Tprime-only、max二者，以及valid-only消融；旧M target保留为失败对照。固定方案后不得逐query选择最接近gold的响应。
3. family0逐姐妹列出改善、伤害、新高估及最大偏差，尤其上述同port控制；同时报告原exact行伤害，不能只看总分上升。
4. 8shape在原机制集只有6个shape，共6M/100M行，进一步gate会缩小。`(+1,-1)`与`(-1,+1)`属于CAL，其余匹配shape属于TRAIN，**没有DEV shape在该门内**。不能把DEV完全不变当作已有跨shape收益；两种CAL方向和不同mechanism/位置是关键后续检查。
5. uniform01开发1M只有很少近邻命中，零伤害不等于覆盖充分。按合同再使用已登记开发数据增加支持，06..10只能作已暴露筛选；11..30以及新0.7B不能回流拟合/选择。本方案若以后开始拟合阈值或收缩参数，必须重新明确全局分组排除。
6. 评估器目前shape索引、原class索引、valid/finite掩码、int32加费和max组合静态一致。已建议增加硬断言：crosscheck summary中的gold/details SHA及逐行核验flag必须匹配本轮；实际envelope文件SHA必须匹配manifest，不能只记录manifest SHA。
7. 非法/zero或gate外输出保持旧逻辑；未来SIMD与scalar尾部逐值相同。memory/RSS和初始化峰值由另一个审查负责；最终晋升仍需同包准确度、资源与真实I/O时间证据，不继承本原型的导出耗时。

当前建议：继续验证S+Tprime的固定小范围候选，不晋升旧middle T，不宣称物理下界，也不据单一family的收益立即扩大半径。

## v2 完整开发观测与 v3 变化位移审查

v2 的 `eval/results.json` 已完成四套既有诊断数据。下表均为固定 `max(source_fee,target_bellman_fee)`，不是按gold逐query择优；family0和均衡机制样本有重叠，不应相加计作独立样本。

| 数据 | gate行 | 改善行 | 伤害行 | 准确度分变化 |
| --- | ---: | ---: | ---: | ---: |
| family0 200k | 200,000 | 22,705 | 0 | +2.1535164192 |
| mechanism均衡1M | 47,500 | 3,852 | 0 | +0.0606897540 |
| coordinate均衡1M | 6,240 | 1,109 | 0 | +0.0234204125 |
| uniform01开发1M | 123 | 15 | 0 | +0.0002002470 |

这些是开发观测，尚未成为最终包性能或新1B准确度证据。评估器已补上本审计要求的gold/details交叉核验身份断言、逐行匹配flag断言，以及实际envelope文件与manifest的SHA匹配。

### 为什么 family62 不能直接放宽原gate

family62为 `block_scan`，原shape `(4,12)`，source x=75、target x=79，8个source y依次246..253，target y依次258..265。前4个source处于可水平跳过的block行段，正x的k12..15都会增加14列实际位移；后4个source已进入中间走廊，恢复名义位移。目标端均在走廊，不发生这种变化。其global geometry无需压缩，但“端点不压缩”不代表“首跳不变”。

元数据将此shape标为 **DEV**。在观察其失分、据此选择新增shape后，它已成为本轮暴露开发诊断；报告可以保留原split字段，但必须另记这种使用，不能再把family62收益当作独立DEV验证。新增四个 `(±4,±12)` 是有明确构造原因的覆盖扩展，并非自动获得独立验证。

### 同一基准上的 signed 响应

对当前架构，所有可穿越block宽度均为14，且没有可垂直穿越block。因此一个有效horizontal changed Net的**forward**真实位移为：

```text
v_actual[k] = (netdx[k] + 14*sign(netdx[k]), netdy[k])
```

源端使用 `Arc(source,o)+C(next_input,d-v_actual[k],target)`。目标端使用 `C(source,d-v_actual[k],previous_output)+terminal_Arc`。target profile的reverse跳跃返回predecessor，所以 `target-predecessor=v_actual[k]`；仍按原forward类型k索引，不能再翻类型或把14项符号反转。

原型计划分别导出ordinary和changed组合，**二者都减同一个原查询C(source,d,target)**。现场按每个type的change bit选择对应项，再加原profile reduced_fee、应用valid/finite mask并取min。changed组合必须保留signed值；不可把changed向量减其自身min归零，否则会抹掉位移变化导致的模型代价差。即使每条物理reduced_fee非负，`changed_C-old_C`仍可能为负。

若新shape的ordinary无条件min不等于旧C，必须记录差异并退回，不可私自归零掩盖。该恒等性只检验旧模型的Bellman代数组合；即使通过，也不证明changed物理路径与C近似完全一致。signed int16的INF32767必须先提升到int32并联合valid/finite mask，再加fee；不得按uint16解释负数或用无符号饱和加法。

拟定 `delta=max(0,S_response,T_response)` 是保留旧预测、只接受正增量的候选政策，负响应应单列数量/范围及消融。它不是因为signed响应仍为非负必要下界，也不能修复当前compressed域的高估。v2继续保留原门和证据，不覆盖其文件。

### 几何费用一次计入的具体边界例

在family62 sister3，source `(75,249)`、target `(79,261)`；gx两端均584，gy从16到24，所以旧净gap geometry为8。

| source type | 真实到达 | 正确child位移 | hop.delay | root方向reduced_fee |
| --- | --- | --- | ---: | ---: |
| k12，名义(+1,0) | (90,249) | (-11,+12) | 292 | 292 |
| k15，名义(+10,0) | (99,249) | (-20,+12) | 390 | 292 |

k15到达处gx=682，所以390由292的block收费和98的gap构成；减去root方向势差98后为292。新的根代数项应为 `C_child+Arc+292+原geo8`，不能再加hop.delay390或重复加292。child从99回到79的有向势差为 `-98+8=-90`，与hop.delay相加得到300，恰等于根geo8加reduced_fee292。若改用child绝对gap106再加hop390，会得到496；这已是不同的child物理几何模型，不能与本轮有向势差费用混用。当前方案仍忽略可能出现的内部非负往返费用，不能据此声称准确修复所有跨block情形。

在source `(75,250)`，k12只到 `(76,250)`，child对target `(79,262)`应为(+3,+12)，不再减14。反向检查可用target `(90,249)` 的k12：predecessor应为 `(75,249)`，仍是forward k12。以上都是固定单跳几何核验，不需要路径求解。

v3实现后至少核验：这两个临界y、±x四种shape方向、反向target、changed位全为横向、全部valid/finite组合、ordinary min恒等、无变化profile在共同8shape上逐项回到v2，以及同端口8姐妹的原exact伤害。child坐标若落到同site仍必须保留direct。即使全部通过，晋升仍需要独立数据和同包资源/时间实测。
