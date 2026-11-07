# 下一轮准确度实验合同

2026-11-04。只使用精简仓库；生产模型及已冻结DIRECT平台包不变。首轮小表/小树失败排除的是具体表达与训练方案，不代表三天优化任务结束。本轮仅推进下面两条路线，不扩大通用树超参搜索，不运行实际路径搜索或枚举路由。

## 路线一：保留端口耦合的16类端点代价响应

### 代码证据与假设

`src/ring/runtime/corner_simd_fast.hpp::Reader::source`在启动时已恢复每个source、相对位移、160个到达输入端口的代价。`src/ring/runtime/corner_expand_fast.hpp::source`随后对目标的6/20/24个fan-in执行`min(middle[p]+arc_cost[p,target])`，只保留一个最终scalar。`src/ring/corner12.hpp`把该scalar无损打包为12bit；`src/ring/derive.hpp`的查询索引只有source、target和dx/dy。因此，相同端口和位移的平移查询在进入位置修正前必然共用同一个值。

这个压缩准确保留了当前模型的最小值，却丢掉“最便宜末端net被板边禁用，或需要额外往返gap费用时，次优net代价是多少”的信息。改动同一个scalar无法同时修复family0的8个不同gold向量；改量化位数也不能补回位置维。首轮单端平均表没有显式保留sp/tp/shape耦合，小树则要从名义port ID和几何重新学会这种组合；已有结果不足以支持这两种表达。

下一假设是：**将原min归约之前的替代代价按16种net类型保留下来，再由真实端点profile选择/加费，会比拟合平均残差更直接地表达近场缺项。** 这些向量由现有资产和静态Arc表代数派生，不使用gold，不调用`endpoint_candidates::solve`、Dijkstra/A*或物理图搜索。

### 固定公式

首版设`M(s,d,p)`为corner解码的160端口中间代价，按类型保留`M+arc`。实际验证发现：M的inactive lane被置为30000，它们可能只是相对于旧无条件min被剪枝，并非受约束时真正不可达。首版虽然满足`min(T)=C`，仍缺少次优类型并制造高估，因此**不能部署该目标向量**。

修正后的v2以完整标量C组合最后一个Net和Arc。设p为目标fan-in输入，o为它的唯一Net前驱输出，k为该Net的正向类型，`u(k)`为名义位移。目标和源端统一定义为：

```text
Tprime[k] = min over fan-in p of C(s,d-u(k),dstmap(net_from[p])) + arc(p,t)
S[k] = min over source fan-out o of arc(s,o) + C(srcmap(net_to[o]),d-u(k),t)
Tslack[k] = Tprime[k] - C(s,d,t)
Sslack[k] = S[k] - C(s,d,t)
target_response = min over valid target net k of Tslack[k] + target_reduced_fee[k]
source_response = min over valid source net k of Sslack[k] + source_reduced_fee[k]
```

没有对应Arc的类型为INF；子位移为(0,0)时保留原direct Arc min。当前架构Net基础代价为0，不能额外加入长度或125等费用。目标端k保持正向类型，只在物理profile索引使用反向sideq，不再次翻转k。

普通S/Tprime无条件最小值必须逐项等于现有C；不相等时整条查询回退原值并记录。**统一减原C，不再按每个向量自身min归零。** 8形状479,232行与32形状1,916,928行都已验证两端`min−C`分布仅为0，因此本轮收益没有夹带核心表内部不闭合校正。这里只有静态表组合；查询时不遍历Arc、不调用hop、不递归求子查询。

两端合成预先固定为：

```text
delta = max(0, source_response, target_response)
prediction = existing_final + delta
```

保留source-only、target-only以及`valid-only`消融，正式候选为上述max组合。**不相加两端response**：同一条短net可能同时是首跳和末跳，直接相加会重复收费。max只表达两个单端必要约束，不宣称等价于联合约束。所有有限项先扩为int32后加费；全INF时回退0并记录。

reduced fee的来源是`hop_cost - directed_gap_potential_difference`；单跳费用为非负。对无位移改变的路径，这些势差相加会望远镜消去，留下端点净gap费及各跳非负附加费。这解释为何18/156的往返费能够作为端点附加量，却不能证明只看两端已覆盖全部内部费用。

### 首轮范围与资源上限

- 仅8个非零位移：`dx,dy∈{-1,0,1}`且不同时为0；不是只挑已有样本的请求答案。它覆盖全208×288端口组合及所有合法位置。
- 查询必须valid、非zero、真实位移等于模型位移、geo_excess为0，两端change_mask为0。compressed-block、中央走廊额外几何及位移变化情形均单独报告为gate外。
- 单端向量大小为`8×208×288×16×uint16 = 15,335,424B`；两端30,670,848B。5532类×16×uint16的fee约177KB，另加valid mask及索引。不新增全维C副本；source派生只缓存所需的少量邻接位移点。
- 首版把向量直接在启动过程中由既有资产派生，包内不增加15MB/30MB文件，ZIP主要增加实现代码。是否满足100 MiB仍以实际打包为准；不能把RAM派生当作无启动成本。
- 在线一次命中只加载固定16项向量及固定profile向量、执行饱和加法/掩码/min归约；没有随路径长度增长的工作。单端至少两次32B读取及归约，双端翻倍，不能只报“一个查表”。
- 8形状只覆盖机制100M中的一部分（±1对角及±1横轴，共6个原shape）；不能声称修复全部近场。uniform前1M的相关行预计很少，具体覆盖必须实测。后续扩大半径前必须先证明当前方向有效并核对RSS与初始化峰值。

### 非下界风险与可证伪条件

这是对**当前相对位移模型**施加端点约束的精确代数响应，不是已证明的全物理图下界。风险包括：QCOR量化；内部block跳跃改变净位移；限制首/末net无法描述内部板边/障碍；只保留类型会共享不同channel的端点收费，但内部路径仍不同。即使gate排除了端点change_mask，内部仍可能经过block。不得以“必要条件”之名直接承诺不会伤害uniform。

先完成无标签恒等检查：目标向量min与旧C一致、普通全valid/零fee profile的response为0、缺类型INF不溢出、两端类型/反向profile索引一致。随后用既有family0完整200k作因果小试：按8姐妹分别报告分数、改动、改善、伤害、新高估和最大偏差；对valid-only与valid+fee分别解释板边和gap效应。若目标约束本身不改善family0、造成大量原exact行变差，或收益仅来自一个已知位置，则停止，不直接扩大表。

通过小试才使用mechanism/coordinate均衡1M及uniform01开发1M，逐类报告gate内/外、board/gap/block、方向和原shape split。必须检验同port平移预测是否出现合理变化，不能只报告整体平均分。候选冻结后，再用预注册uniform01..05扩大开发支撑，06..10做一次候选筛选；新0.7B留最终验收。已打开的11..30不参与拟合或本轮选择。

向量本身不拟合标签。若后续需要拟合收缩/选择规则，应重新登记方案：mechanism CAL/DEV shape全局排除；coordinate留出source与uniform留出pair也须从其他训练数据中全局排除，或明确不宣称全局独立。本轮不以逐行标准误代替shape/source聚类不确定性。

晋升要求是机制或坐标确有跨位置收益、uniform开发/筛选不降、最终同包仍>99.3、RSS≤2e9、ZIP≤100 MiB、单线程，并通过真实两列I/O计时。若固定向量min的额外工作抵消了现有速度收益，则不晋升；模型再有解释力也不能替代双目标实测。

## 路线二：只扩大固定72576键的统计支撑

这条路线的优势是没有新增查询key、特征、表大小或查表次数；按用户最新优先级，它当前次于坐标/机制失分修复。首轮1M中训练仅占用5263个key，达到128行的只有572个；改176桶后开发留出提升0.002253分。扩大到已登记的uniform01..05共50M有机会提高稀疏桶的可靠性、减少小样本叶值方差，但不会补上键里没有的板边/port耦合，不能作为旧机制集的结构修复。

固定原72576混合进制键、原int8表接口、同一pair-hash 70/30开发划分、一次候选、原整数增量范围[-32,64]、min_support128，先不扫新阈值或新键。统计对象是**实际部署顺序**`max(0,plus_median + fitted_table[key])`，不是一律`clamped_old_final+delta`；两者在负旧残差导致截零时可能不同。invalid/zero输出必须维持原gate，不得让统计补偿绕过gate。

不导出50M×72个float的14.4GB诊断矩阵。独立实验collector仅导出key、plus_median、final及有效标志，约8–12B/行；或者分批流式送到独立统计器。gold只由外部统计器读取，collector/生产推理不读标签。每批核对行数、输入SHA和查询顺序，并以现有1M完整诊断逐行核对key与最终值。

官方tanh依赖gold分母，单纯残差均值/直方图不是精确充分统计。可在C++按固定97个delta直接累计每key损失，或先做标签无关分块，保留足以重算精确损失的`(key,gold,plus_median,count)`计数；不得用近似加权median损失冒充最终目标。50M×97约48.5亿次候选损失评价，是离线成本，需要单独排程，不能抢正式计时CPU。可先用开发01中的更大固定前缀估计占用率/吞吐，**只决定是否值得收集50M，不用来扫模型参数**。

拟合只使用各pair的TRAIN行；30%始终只是开发留出。一次候选冻结后在06..10筛选，若增益方向不一致、原exact明显受损且总分不升，或int8溢出，则回退原表，不因支撑增加就强制改桶。不要求拟合表与原forest数值相同；必须单独指纹、标记fitted，并确保SIMD与scalar尾部读同一表。最终无损header继续保留。

本路线可能只有千分之几分的收益；其价值是零额外查询成本及增加>99.3的余量。50M支撑变大不保证收益增大，不能把训练分、局部桶改进或本地外推当作平台/新1B结果。

## v2固定8形状的结果

`tools/experiments/endpoint_envelope.cpp`及同名Python wrapper导出无标签表，`evaluate_endpoint_envelope.py --target-mode bellman`应用物理profile后评分。正确目标表是`target_bellman_slack.u16`；旧`target_slack.u16`仅保留首版失败证据。证据目录为`build/experiments/endpoint-envelope-v2/`。

| 已暴露开发数据 | 原分数 | v2分数 | 改善行 | 伤害/新高估 |
| --- | ---: | ---: | ---: | ---: |
| family0完整200k | 95.141668931 | 97.295185350 | 22,705 | 0/0 |
| mechanism均衡1M | 98.266005710 | 98.326695464 | 3,852 | 0/0 |
| coordinate均衡1M | 98.430435207 | 98.453855619 | 1,109 | 0/0 |
| uniform01前1M | 99.364003819 | 99.364204066 | 15 | 0/0 |

均衡样本覆盖全部4000机制姐妹和全部25,000坐标对，但每组只有250/40条端口组合，不能称为完整100M/1B验收。uniform只命中123行，收益很小，不外推为新1B保障。零伤害是这些实测行的事实，不是物理下界证明。

## v3：变化位移必须进入子表索引

family62的源端change_mask为61440，正向水平类型12..15会多跳14格；仅扩大shape、仍排除change_mask，无法修复它。v3另外派生变化类型的代价：将上述公式的`u(k)`替换为`u'(k)=(netdx+14*sign(netdx),netdy)`。运行时按原physical profile每个类型的change bit选择普通或变化槽，**所有槽仍减同一个原C**。变化表有负项，使用int16、INF32767，先扩int32再做valid/finite筛选及加费。正向和反向目标都使用正向k对应的`d-u'`。

编译期/导出时检查当前所有block均无纵向跳跃，水平跳宽14、费用292；若架构变了应失败，不能悄悄复用。v3 gate保留valid、非zero、真实位移=模型位移、geo_excess=0与普通S/Tprime恒等检查，允许水平changed类型。`geo_excess`包含原endpoint normalization extra，当前不减去它放宽gate。最终政策仍为`max(0,Sresponse,Tresponse)`，原始负response另行统计。因此本轮不会修复已压缩跨block的高估；它们保留在gate外单独报损失。

费用仍只加入reduced_fee一次。例如family62 sister3 `(75,249)→(79,261)` 原geo=8，k15实际Net费用390=292+98gap，而reduced_fee=292。应使用原geo8和响应中的292；不能再加390，也不能混入子位移绝对geo106。变化位移的作用由C子索引表达，不视作单纯附加fee。

预定义12形状是v2的8形状加`(±4,±12)`；32形状再加`(±2,±4),(±4,±2),(±8,±4),(±8,±16),(±12,±8)`。这是固定结构预设，没有拟合表值或扫描阈值。但family62原split=DEV已被查看并参与设计，必须称为**已暴露开发诊断**；不能借旧split名称宣称独立DEV泛化。

独立导出器`tools/experiments/endpoint_envelope_changed.cpp`，调用`endpoint_envelope.py --variant changed --shape-count 32`。证据`build/experiments/endpoint-envelope-v3-32/manifest.json`记录全部依赖及导出文件SHA；普通两端min−C各为`{0:1916928}`，普通/变化有限值范围[-209,668]，不需要有损截断。

| 已暴露开发数据 | 原分数 | v3-12 | v3-32 | v3-32改善行 | 伤害/新高估 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.266005710 | 98.434551861 | 98.624326016 | 19,399 | 0/0 |
| coordinate均衡1M | 98.430435207 | 98.464163482 | 98.469352664 | 1,778 | 0/0 |
| uniform01前1M | 99.364003819 | 99.364223724 | 99.364481804 | 29 | 0/0 |

v3-32分别命中300,000/11,080/508行。全部3M上空响应和加费后的负响应计数均为0；负变化槽存在，但在这些物理profile中未形成最终负response。详细逐4000/25,000组收益与损伤在`eval/*.groups.csv`，每行5种消融delta在`eval/*.deltas.npz`。baseline预测CSV已和gold请求顺序及diag final列逐行核对，评估器断言文件SHA与交叉核对summary绑定一致，也核验每个加载向量文件的SHA。

### family62完整200k核验

metadata确认family62对应`data/mechanism_100m/data_63.csv`，8姐妹各25,000条。使用原冻结diagnostic二进制（SHA256 `5d8c365e2f02fdaed4317b3cf1750f0b439414d5dd690d9f9d8a712a7db55c04`）独立生成诊断，200k请求和预测值逐行交叉核验。报告`build/experiments/endpoint-envelope-v3-32/eval-family62/family62.json`含各姐妹全部5种消融。

总体85.250908447→**95.271567285**，54,354行改善，原exact141,344→168,883，under58,656→31,117；伤害、原exact伤害、新高估、旧/新over均为0。source-only为95.241889918，target-only为87.327554093，max组合略优。

| 姐妹 | 源y | 原分数 | v3分数 | 改善行 | 新exact | 剩余under |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 246 | 69.710158494 | 88.559104488 | 13,299 | 16,801 | 8,199 |
| 1 | 247 | 69.711041521 | 88.560078036 | 13,299 | 16,801 | 8,199 |
| 2 | 248 | 71.300515747 | 92.051893695 | 13,299 | 17,345 | 7,655 |
| 3 | 249 | 71.875339497 | 93.286565657 | 13,299 | 18,346 | 6,654 |
| 4 | 250 | 99.602954164 | 99.845434926 | 899 | 24,774 | 226 |
| 5 | 251 | 99.852573242 | 99.882059920 | 137 | 24,858 | 142 |
| 6 | 252 | 99.977342458 | 99.993700779 | 61 | 24,979 | 21 |
| 7 | 253 | 99.977342458 | 99.993700779 | 61 | 24,979 | 21 |

原均衡样本姐妹0/1的70.9612→90.0878只代表各250条抽样，不能替代上表完整组数字。

### 独立有损候选：固定scale=2，先验证32形状

在无损v3-32之外，只试一次预先固定的量化：对所有finite signed G存`q=min(floor(G/2),127)`，q为int8，重构`Gq=2*q`。若任何finite G低于−256，整个候选拒绝，不能截低或临时改scale。INF由静态support独立保存；不把−128或127当INF，未支持槽的零字节也不能被视作真实零代价。负数使用数学floor，例如−209→−105→−210，不是C++除法向零截断。

逐项`Gq<=G`，且有效/有限集合、费用、gate和empty回退不变，故每侧min不增，最终`0<=delta_q<=delta_exact`。这只证明响应弱化；若原无损响应在未见行已经伤害，不能据此保证量化无伤害。对本轮无损候选已验证无伤害的行，量化输出落在旧预测和无损预测之间，因此同样不增该行绝对误差。

独立工具`quantize_endpoint_envelope.py`核验源manifest和所有资产SHA，逐shape检查静态support、负数范围和逐项单调，导出int8文件及供原评估器读取的int16重构视图；后者仅为离线adapter，不允许生产同时保留。结果在`build/experiments/endpoint-envelope-v3-32-q2clip127/`。`compare_envelope_quantization.py`核对相同数据身份、gate与5种消融全部3.2M行的`0<=delta_q<=delta_exact`，均通过。原型全部finite范围最低−209，不触发−256拒绝。

| 数据 | 无损v3-32分数 | 固定q2分数 | 丢失分数 | 保留原增益 |
| --- | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.624326016 | 98.617894640 | 0.006431376 | 98.205% |
| coordinate均衡1M | 98.469352664 | 98.468669435 | 0.000683229 | 98.244% |
| uniform01前1M | 99.364481804 | 99.364473331 | 0.000008473 | 98.227% |
| family62完整200k | 95.271567285 | 95.173826253 | 0.097741032 | 99.025% |

相对原始baseline的伤害、原exact伤害、新高估均0。相对无损候选，分别8407/814/13/26811行响应减小，最大分别99/23/1/1；分别927/59/1/495行的修正变成0。量化并非保持exact：family62的新exact从无损168,883降为155,396，主要是向下舍入1令原本刚好修正到gold的行仍低1。每姐妹和完整分组结果仍在该目录`eval/*.json`及`*.groups.csv`，不能只用保留98%增益掩盖exact数量差异。

这个固定参数的收益保留率支持提出一次64形状配置，尚不构成替换无损生产候选的结论。`propose_envelope_shapes64.py`登记`proposed-shapes64.json`（SHA256 `634233fa682bf52fb691c92a5e16751e0aa6f768684c02df983e4e08260a7622`）：保留原32形状，再加轴向`(±2,0),(±4,0),(±10,0),(0,±2),(0,±4),(0,±12)`，以及`(±1,±2),(±2,±1),(±1,±4),(±4,±1),(±4,±4)`的全部四象限，共64形状。新增集合按net尺度与符号对称预定义，没有看新形状标签后调整。

64形状都避开旧median活跃区；全部普通/变化child范围为|x|≤36、|y|≤28。普通和水平changed ragged int8总127,991,808B，等于无损32形状相应int16总量，尚未计fee、support、guard、启动临时对象，也不是RSS实测。后续必须检查64形状原C闭合和G下界，分开报告原32量化损失与新增32收益；若拒绝条件触发不扫描其他scale。

### 固定64形状执行结果与冻结身份

获得执行授权后按上述同一proposal完整构造，没有删除未获利形状或调整量化参数。无标签精确参考`build/experiments/endpoint-envelope-v3-64-exact-reference/manifest.json`的SHA为`c623c7ad964444dcc0380b9cd4edbc1218efb7fd2da3588d5a9bdce9b6a1b854`；全3,833,856行普通S/Tprime min−C各只有0，finite仍在[-209,668]，全部下界/child域检查通过。

冻结量化候选目录`build/experiments/endpoint-envelope-v3-64-q2clip127/`，manifest SHA为`41794dffc08dbf9be0d39a576932201ef05f439be06cbb6acb7dc6f64c424d6c`。它保留注册64的shape顺序；量化规则和gate谓词与q32一致，**shape集合按64项扩展**。四份`.q2.i8`为完整离线oracle，`.i16`是重构评估视图，production只应存ragged int8。

| 数据 | q64分数 | 相对原baseline | 相对无损32 | 新增32相对q32收益 | 伤害/新over相对baseline |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.694138969 | +0.428133259 | +0.069812953 | +0.076244329 | 0/0 |
| coordinate均衡1M | 98.524726934 | +0.094291728 | +0.055374270 | +0.056057500 | 0/0 |
| uniform01前1M | 99.365385951 | +0.001382132 | +0.000904147 | +0.000912620 | 0/0 |
| family62完整200k | 95.173826253 | +9.922917805 | −0.097741032 | 0 | 0/0 |

三套主样本整体均优于无损32，但不能称逐行支配：原32量化造成相对无损版的8407/814/13条退步仍存在，新形状收益补偿后总分更高；family62没有新增shape收益，保持量化带来的0.097741分损失。相对原始baseline，四套记录的伤害、原exact伤害、新over均0。这里是320万评估记录，family62与均衡机制有交叠，并非320万独立新请求或盲测。

`expansion-comparison.json`及`.shapes.csv`列出每数据集全部64形状，新增32包含空组：机制4个非空、40,000行；坐标32个全非空、16,160行、gate15,840；uniform32个全非空、513行、gate503；family62新增组全部空。总gate分别340,000/26,920/1,011/200,000。所有实际注册行均核验旧final=core+geo且旧correction_eligible=0，未混入旧median重叠校正。

`audit_envelope_expansion.py`逐字节核对q64四张表前32形状与q32相同；family62完整200k的5种消融delta逐项相同，连npz SHA均为`7223b32d629fa6c2bf500cd1d067727e75328525615dec2b70d7d44a4f4640a6`。证据`prefix-family62-audit.json`，SHA为`6b3f32cfb72fb53b2a7b9941be6c01eee0388e91d42b1bb839bdffb17162e00f`。

同一`prepare_envelope_expected.py --candidate q64`已生成4份生产验收CSV，目录`expected-production-v1/`，manifest SHA为`04fda6648ba133d8c518f8c6d0cefe649cfcd180740f46092b5ba22352c79bf0`。重核所有查询字段、冻结final与诊断身份，独立从固定量化表重算delta，并检查gate外/invalid/zero不变及int32范围。该候选已交runtime做独立宏集成；现阶段仍不把原型评估当成同包资源、完整100M/1B或平台时间验收。

### 后续只读变体：winner证书与即时固定表组合

coordinate当前提升小的一个原因是注册shape覆盖低。一个未实施的替代表示是覆盖`|dx|<=12, |dy|<=24`的1224个非零shape，只为每个sp/tp存普通S和Tprime各4bit的获胜类型，联合表73,322,496B；异常时再即时做固定Arc-C_child组合。普通及水平变化child范围不超过C±36，没有多跳递归或队列搜索。它沿用现有代数公式，但与当前“查询不遍历Arc”的实现合同不同，实施前需明确登记和独立计时。

快拒绝证书为：普通获胜候选的cost=C，物理类型valid、fee=0，且该类型**未changed**。这样真实候选集合中仍含值0，因此response的min≤0，`max(0,response)=0`。其他changed类型可以使min更负，并不破坏“无正修正”结论；但不能声称signed min恰好为0。两端各自获证可分别跳过，只有两端均获证才可跳过整个响应。缺普通恒等检查或winner本身changed时都不能使用此证书。

新1224形状不能从已验32形状推断Bellman恒等。可启动时断言全域恒等，否则拒绝该候选；若允许局部回退，需要另外存一致性标记并计入容量。每个类型含多个channel，异常计算并非每端最多16次C读取：源Arc-Net支持16至26条，目标fan-in为6/20/24条，双端最多50次分散C读取，之后才按类型/全局归约。普通winner全域构建要做`1224×(3968×288+5824×208)=2,881,511,424`次候选更新；即使按目标向量批处理，启动成本也可能抵消查询速度收益。原来的12bit C解码和位置profile读取均不是免费操作。

上述28.8亿是候选更新次数，不等于唯一C读取次数；可按child source/位移、目标前驱向量复用并SIMD归约。现corner_expand也可能顺带保留旧M里一个达到C的目标winner：旧M不完整否定的是受约束次优代价，不否定已达到C的具体候选。但源winner仍有新增工作，完整初始化成本必须实测，不能用因式化可能性替代计时。

扩大范围还会进入旧median/forest生效区。当前32形状全部满足`absdx<10或absdy<12`；在三套1M中注册shape的300,000/11,440/518行上，旧final均逐行等于core+geo，correction_eligible为0。因此当前`old+response`没有叠加已有近场校正。1224形状包含`absdx>=10且absdy>=12`，不能继续无条件叠加端点response；需另登记例如`max(old_final,core_plus_geo+response)`的组合政策，独立验证重叠校正、负森林及原高估行。这不改变当前v3-32合同。

这仅是语义和容量推导，没有宣称快于ragged向量；尚未生成73MB表、拟合或启动大扫描。若继续，应先在现32形状统计快拒绝率和异常类型，再测固定C读取的真实成本，明确是否适合全域。稳定v3-32完整数据及同包资源核验优先。

## 当前执行状态与资源边界

生产可选v2与无损v3-32集成由runtime负责人单独完成；无损v3-32四份320万行CSV已逐字节等于原型expected，全表122,683,392个值等价，实测峰RSS1,953,615,872B、持久新增132,329,720B，envelope初始化0.492–0.548秒。它是本地非PGO验证，不能当平台时间。Q64生产宏另行集成，已送平台DIRECT ZIP不动。生产构表从既有永久packed C分行派生，不保存原型的全局probe副本，也不能先dense后复制ragged造成峰值超限。包无需存派生向量，但新增代码仍须实际打包核验。

生产逐字节验收预期输出已由`tools/experiments/prepare_envelope_expected.py`写入`build/experiments/endpoint-envelope-v3-32/expected-production-v1/`，覆盖mechanism/coordinate/uniform各1M及family62完整200k。该工具固定原型manifest指纹，核验所有向量与profile身份，独立重算每行delta并与已保存npz一致；随后逐行复核冻结CSV的From/To与gold、final与diag，按原字节保留delta=0行。manifest记录baseline/delta/诊断/交叉核对证据/原型与expected SHA、行数以及长度前缀UTF-8查询序列SHA；拒绝输入身份漂移、目录覆盖或int32溢出。这些expected是验收oracle，不是运行时查询答案缓存。

下一步是生产实现逐值/逐行等价、完整500实验100M与更多coordinate覆盖，以及新uniform守门和计时。已有开发结果足以支持继续实施，尚不足以宣称最终同包满足准确度/资源/平台时间全部目标。压缩跨block高估与未注册shape的端点/内部位置约束仍为明确剩余问题。
