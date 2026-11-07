# coordinate1B 与 mechanism100M 开发数据审计

日期：2026-11-04。用户所指准确度下降发生在坐标1B和500组机制实验100M；旧公开集与uniform的对比不能回答这个问题。本次仅在精简仓库内读取元数据、生成器源码、架构JSON、归档包和已经产生的预测，没有启动新的oracle搜索、重建gold或大型推理。

## 当前结论

目前没有发现这两套数据的架构版本、端点规范化、canonical端口映射或CSV分组错位。相反，mechanism第一family已经提供了明确的模型位置依赖缺失证据：相同25,000个port对在8处位置得到完全相同的预测，gold却显著随位置变化；所有错误均为低估，贴近上边界的一组准确度只有86.0883。

非均匀采样确实放大了近场和边界问题，但不能据此忽略这些问题。这里需要区分三个层次：已确认的预测不随必要位置变化、待定位的具体物理费用来源、与最终均匀总体中这些问题所占比例。当前证据确认第一层，对“边界绕行”和“绕返跨gap”给出有针对性的假设；尚未逐条证明最短路径机制。

## 架构与gold定义

两套完整数据的summary均记录 `label_type=audited_graph_exact`、`engine_this_run=field`。坐标数据执行200,000次source field；机制数据执行400,000次source field，均非使用模型预测生成标签。坐标state记录A*调用为0，机制实现只支持field。

独立从JSON和编译头解析后核对通过：

| 内容 | 已核对范围 |
| --- | --- |
| 端口 | 496个名称集合一致 |
| Arc | 8,192条 `(from,to,delay)` 多重集合与offset/edges数组完全一致 |
| Net | 160条from/to及dx/dy全部一致；net_to/net_from数量一致 |
| 有效site | 60,200个JSON坐标与exists数组逐项一致 |
| Gap | gx/gy每个坐标均等于对应JSON线在该坐标之前的延时累计 |
| 架构身份 | 当前 `arch_data.hpp` SHA为 `65c8be05169d2270317293d60c7da4f556b4e63bf803ef56237363f4559abd58`，匹配两套数据metadata/state |

block定义也与当前共享实现一致：左下方 `[0,15]×[0,99]` 不可穿越；中央x=76..89的6个50行block允许水平跳过14列，并收费292，垂直不可穿越。Gap JSON的 `site=9` 表示9与10之间的边界；生成器扫描使用第一个累计值改变的位置10，属于同一边界的另一种编号方式，不是off-by-one。

两份 `generators/{coordinate,mechanism}/field_solver.hpp` 换行归一后完全相同。其物理图由208种有出Arc的输入状态构成：一次转移为本地Arc加真实 `routing::hop` Net，最终到达目标时再以本地Arc结束。合并边仅限相同输入、相同Net类型和相同到达端口的平行边，保留最小Arc代价；因此这些边的物理去向和费用相同。目标作为终端sink进入全局Dijkstra队列，只有弹出settle后才确认答案，不是第一次发现即结束。无模型quantization或短视野截断参与field标签。

`routing::hop` 对每次真实跳跃执行block跳过、有效终点检查及gap收费。与之相比，runtime的endpoint几何补偿只描述端点净gap、特定同band跨block压缩，以及中央走廊的近似绕行项；二者不应该被混称为同一个“规范化”。真实路径中绕返过同一gap两次可能产生端点净gap没有表达的费用。

归档生成器包包含历史validation：坐标有131次field-vs-FastExact、5,000标签字节对比及小样本独立oracle零差异记录；机制有小样本跨线程/恢复一致和独立oracle零差异记录。这些是仓内历史证据，本轮未重跑，不能当作本轮对所有gold逐条重算。归档包里的5个架构JSON与现有文件逐字节一致，两个generate_data.exe的SHA均符合各自validation记录。

迁移后的field_solver源码SHA不同于归档build.hashes中的历史SHA；当前源码之间一致和逻辑审计不能替代原二进制构建的字节级复现。此差异本身不是gold错误证据。本轮未访问历史记录里出现的原仓库路径。

## canonical端口与行映射

源角色是208个 `srcmap>=0` 的端口，目标角色是288个 `dstmap>=0` 的端口。全部源满足 `net_to[source]<0`，全部目标满足 `net_from[target]<0`；生成器还有编译期断言。故两套采样都不需要端点Net归一化，坐标保持原值，endpoint extra=0。

metadata中的 `source_port_ids`/`target_port_ids` 是 **srcmap/dstmap的canonical编号，不是496个架构端口的raw索引**。必须用 `ports.csv` 的role、canonical_id、port_name映射。已逐项核对两套ports.csv与编译数组一致；实际CSV Formatter按raw port查 `arch::names` 写名字。误把metadata canonical ID当raw ID，会制造诊断分组错误，但当前生成器的标签/格式化链路没有这样混用。

本轮轻量全元数据检查通过：

- coordinate的25,000坐标对唯一；mechanism的4,000坐标对唯一。所有端点是有效site、起终site不同。
- 所有源/目标端口列表长度和唯一性正确，行区间从1连续覆盖至1B/100M。
- 独立按生成器定义重算metadata plan SHA，分别得到 `466f27062a6dc859b378a85ff26ed74283ee769aebec115848015aac9bb48248` 和 `0e87de49b97ecfb472b13190b699bb0d2346f98dd04e7e2f1d1c914cd47fbcdc`，均匹配。
- 100个coordinate shard与500个mechanism shard的首条请求，都与metadata经ports映射的期望请求相符。这是首行抽查，不冒充逐条映射复验。
- mechanism归档包的families/groups/ports/sampling四个plan文件与当前metadata逐字节一致。

坐标生成器按source、group、source_port、target_port写行；field求值的positions也按同一行索引回填。机制生成器按family、sister、source_port、target_port回填和输出。未发现端口矩形转置、缓存跨family错位或一基/零基索引错位。

## coordinate1B具体覆盖了什么

布局为1000源坐标×每源25目标×200源端口×200目标端口。每个源贡献1M行；每个坐标对贡献40,000行；每个10M shard恰含10源。第一shard的准确度不是完整1B准确度，不能只看前缀代表所有源层。

源空间分成6×6空间tile，每tile再按endpoint邻近类型分层。分类优先级为block近邻覆盖gap近邻，gap覆盖board近邻；不是四个重叠标签。源选择轮流覆盖非空层，不按各层总体人数等比例抽样。

| 源类型 | 有效site总体数量 | 已选源数 | 已选数据行占比 |
| --- | ---: | ---: | ---: |
| interior | 25,627 | 351 | 35.1% |
| board_edge_2 | 1,521 | 142 | 14.2% |
| gap_near_2 | 31,256 | 366 | 36.6% |
| block_near_2 | 1,796 | 141 | 14.1% |

board近邻原本仅占site总体约2.53%，block近邻约2.98%，这份数据分别提升至14.2%和14.1%。这会放大边界相关模型漏项，但这些请求本身是合法、值得修复的请求。

目标按raw有向象限×Chebyshev距离×endpoint地形分层，25个目标轮流覆盖非空层。距离实际行占比为近37.156%、中35.796%、远27.048%。`different_gap_intervals` 只比较端点所在gap累计区间；`block_bbox_straddle` 只检查端点bounding box与block的水平跨越/纵向相交，不保证实际最短路径穿block。

## 500机制实验具体覆盖了什么

500family对应100个有向shape×5种机制。每family有8个姐妹坐标，每坐标100×250端口，共200,000行；每shape贡献1M行，5种机制各20M行。同shape在所有机制及所有姐妹中共享同一组port角色，适合做匹配比较。

shape列表固定包含近50、中30、远20，因此行数恰为50M/30M/20M。近的定义为raw `max(abs(dx),abs(dy))<=32`，中为33..128，远为129+。同一个有向shape始终共享TRAIN/CAL/DEV，实际family数320/55/125；不能把姐妹或同shape不同机制拆散做独立验证。

| 机制 | 构造时真正保证的性质 | 不保证的性质 |
| --- | --- | --- |
| translation | 固定有向shape，8个不同合法平移位置，端口相同 | 远离gap/block/边界，或gold平移不变 |
| gap_scan | 选一个gap边界，source或target对齐后做8个连续偏移；整组合法才接受 | 每个姐妹都让最短路径跨该gap，或只跨一次 |
| block_scan | 选block的水平上下边界，端点位于其左/右外侧一列，沿y连续扫描 | 两端横跨整个block，或最短路径一定穿该block |
| board_edge | 非竖直shape沿x板边，纯竖直shape沿y板边；source从边缘8个连续位置向内 | 最优无界路径不越界；所有路径影响相同 |
| ordinary_control | 两端距板边至少3，±2邻域gap累计值不变，且不在block外扩3的矩形内 | 两端间没有gap/block，最短路径不绕返，或模型一定正确 |

构造不读取模型预测或gold来选位置。整组8姐妹必须一起合法并且坐标对唯一，没有跳过一个不合法姐妹再拼接不连续扫描。现有ordinary_control中14.275M/20M行的端点位于不同gap累计区间，且有中央走廊跨band样本；“ordinary”只是endpoint局部条件，不能当作物理路由完全普通的证明。

## raw shape与runtime执行区不可混用

canonical端点坐标虽然不移动，runtime仍可能在同一crossable block band、两端横跨中央block时将dx压缩14并加292。它还对两端都在中央走廊且跨100行band的情况添加几何绕行补偿。因此应同时统计raw shape和runtime normalized dx/dy。

仅用metadata坐标和当前几何规则推导的执行分区如下，没有读取gold来挑选：

| 数据 | corner36 | ring（x≤36，37≤abs(y)≤48） | H48远场 | V远场 |
| --- | ---: | ---: | ---: | ---: |
| coordinate1B | 414.760M | 55.640M | 52.760M | 476.840M |
| mechanism100M | 54.000M | 0.150M | 5.850M | 40.000M |

机制的raw中距 `(+/-8,+/-33)` 仍进入corner36，故50M“近”不等于54M corner。endpoint校正的几何eligibility只有coordinate441.680M和mechanism43.175M；coordinate近距371.560M中286.560M关闭，mechanism近距50M中38.675M关闭；不能把“median没有发挥作用”直接当作资产加载失败。

## 第一mechanism family的具体缺陷证据

root已得到coordinate第一10M的准确度约98.265371；mechanism第一200k为95.141669，159,501精确、40,499低估、0高估。这两项仅分别覆盖10源和1个family，完整覆盖样本由算法负责人继续准备。

mechanism data_01是family0、translation、shape=(+1,+1)、TRAIN。逐行比较现有gold和已有预测并核对port顺序后：8个姐妹的25,000维预测向量完全相同，预测范围155..626；所有endpoint净gap为0、extra=0，全部进入corner36，endpoint median的近场eligibility关闭。

| 姐妹索引 | source → target | 准确度分 | 低估数/25,000 | MAE | 最大低估 |
| --- | --- | ---: | ---: | ---: | ---: |
| 0 | (32,527) → (33,528) | 97.055268 | 5,237 | 3.46040 | 115 |
| 1 | (96,60) → (97,61) | 93.207731 | 6,791 | 9.17016 | 196 |
| 2 | (112,503) → (113,504) | 94.448119 | 5,652 | 7.26184 | 156 |
| 3 | (86,276) → (87,277) | 99.110684 | 1,622 | 1.21592 | 104 |
| 4 | (101,520) → (102,521) | 96.636900 | 4,208 | 4.54320 | 106 |
| 5 | (109,548) → (110,549) | 86.088305 | 10,032 | 19.74908 | 310 |
| 6 | (43,535) → (44,536) | 95.801763 | 4,483 | 5.95416 | 156 |
| 7 | (28,398) → (29,399) | 98.784581 | 2,474 | 1.66628 | 46 |

每组高估数均为0。贴y=549板边的sister5最差，支持有限边界约束漏项的优先假设。sister0/4/7有高频误差-18，sister6有100条-156，分别与9/78延时gap的往返费用相符；但没有逐条路径证据，不能将这些差值直接等同于已经证明的路由。

当前4树只含q1、median、dx/absdx/absdy、kx/ky、min/max x、eligibility及slope/margin/lift，没有y坐标、板边距离或gap相位特征。对这个family，近场lookup只按shape和port对索引，几何净费用又为0；位置变化确实没有进入最终预测。损失不是仅由给短路径分配较高相对权重造成：不同位置的gold不同而模型输出完全同一，已经显示真实表达能力不足。相对tanh评分再把这些短gold上的绝对误差放大。

## 下一步诊断口径

`tools/diagnose_development_sets.py` 后续生成的平衡1M样本覆盖全部25,000坐标对，或全部500family×8姐妹。coordinate每组40/40,000行，mechanism每组250/25,000行，保持原数据每组权重相同；mechanism每个target秩恰一次、source秩各2/3次，同shape所有机制和姐妹共享端口对，适合匹配差分。选择只依赖固定seed、metadata与hash排列，在打开gold前保存selected row清单SHA；采样时逐条验证已选请求与canonical端口映射一致并拷贝标签，没有按预测/误差筛选。

上述1M可作既有开发集的平衡诊断，但不是新的均匀总体或独立测试集。plan中的0.01/0.001只能解释为把hash排列视作随机置换时的名义单行纳入率；固定seed选择本身不提供严格设计无偏性的随机抽样证明。也不能将1M行当独立样本计算置信区间：同shape跨8姐妹及5种机制共享端口选择，相关性很强。训练/验证继续保持有向shape原有TRAIN/CAL/DEV分组；coordinate保留源/坐标对分组。采样器记录完整输入SHA来自原summary而未本轮重算，已选数据的SHA和metadata请求匹配是本轮直接证据。

1. 先按全部500family的shape×mechanism×sister统计总分损失贡献、低估/高估、gold尺度、实际执行区与校正eligibility；保留每行分母gold，不能只比较MAE。
2. 对相同port矩形的姐妹，比较 `gold(位置A)-gold(位置B)` 与 `pred(位置A)-pred(位置B)`。这能直接隔离模型是否表达了位置效应，且不需要把field/oracle搜索搬入提交方案。
3. 分开评估端点gap净收费、板边距离、邻近gap方向、中央走廊/跨block几何、近场port模式。只有剩余差异明确后再决定可复用、非搜索的修正表或解析项；不能把每个请求gold直接缓存成答案。
4. 保持固定数据、固定程序做前后比较；不能用本次开发集的分层加权分数代替原始行均值，更不能因其非均匀而舍弃。最终uniform验收另行保留真实总体口径。

本轮没有发现足以否定这两套gold的数据生成bug，也没有完成逐条gold重算。若后续出现输出错序、metadata role混用、非法endpoint、或物理图定义冲突，应先作为数据/管线问题处理；当前最强证据指向近场位置相关费用缺项。
