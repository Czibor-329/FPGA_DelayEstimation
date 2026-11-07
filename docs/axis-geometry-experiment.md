# C1B几何分层与固定56轴向扩展

本轮只使用精简仓库中已暴露的完整C1B分组统计和既有C/M/U诊断样本。Q64生产模型、二进制和已送平台包保持独立冻结；新增实验不读取原仓库、不运行实际路径搜索。完整C1B聚合参与了方向选择，因此这里没有独立留出或盲测主张。

## 先区分两类几何误差

输入为`build/experiments/accuracy/coordinate-full1b-groups/group_scores.csv`，包含25,000个完整40,000端口组合的坐标组，整体分数98.428425407。`inspect_coordinate_geometry.py`只读该5MB聚合文件与架构gy表，按`fast_geometry.hpp`精确重算compression条件：端点在x<76和x≥90两侧、同一50行band、band偶数、gy相同。不能只用raw距离或“跨过中央区域”替代这个条件。

| C1B完整分组 | 行数 | 分数 | 全局损失贡献 | under行 | over行 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 全部compression | 47.52M | 98.220750 | 0.084550 | 8,513,678 | 8,210,259 |
| compression且两端距同一合法open行≤12 | 2.52M | 92.683330 | 0.018438 | 173,957 | 883,998 |
| compression、上述近边且actual dx≤36/absdy≤12 | 1.96M | 91.824959 | 0.016023 | 39,349 | 545,895 |
| 非compression core36纯轴向 | 44.96M | 94.697247 | 0.238412 | 9,663,810 | 0 |
| 本轮56轴向、Q64未覆盖 | 20.76M | 95.522001 | 0.092963 | 3,881,370 | 0 |

compression使dx固定缩短14并加292，没有比较靠近开放行的其他几何情形。完整组中确有强高估例：`(75,348)→(90,349)`分数59.173169，40,000行中32,583高估、106低估；`(90,49)→(71,49)`分数63.217858，25,275高估、0低估。但整个compression区域仍含大量低估和精确行，不能统一减292，也不能把其全部误差归因于收费过高。

原单纯B几何残差表没有端口耦合且开发支撑不足。一个更复杂的open-row替代支路可以尝试首/末垂直Net加中间C的固定代数组合，但中间C并不保证留在开放带，故它不是已证明的合法物理上界。直接对其取min可能新造低估；反射dy或替换absolute gap也没有现成的端口方向对称证明。本轮不仓促实施这个支路。

相较之下，非compression轴向的剩余损失更大，且能原样延续已核对的端点S/Tprime代数。轴向低估不等于已证明全部由端点引起；以下小实验用于直接证伪它能否修复其中一部分。完整分层证据为`geometry-inspection-v2.json`；聚合只有总tanh损失，不能从组bias强行拆出精确的under/over tanh贡献。

## 唯一固定56形状合同

范围为`dy=0,0<|dx|≤12`以及`dx=0,0<|dy|≤24`，排除Q64已注册的16个轴形状。顺序先dx从−12到12，再dy从−24到24，跳过0和原Q64项，共56项。全部保留，没有依据收益删形状。

gate保持valid、非zero、实际位移等于模型位移、geo_excess=0，且形状属于上述集合。geo_excess包含raw端点归一化extra，不能偷偷减掉它放宽gate。零轴方向采用`q=(dx<0)|((dy<0)<<1)`，即0按正向处理；source原class用q，target原class用q+4，target的Net type仍为正向k。

所有child均在现有C±36窗口内。当前架构Net基础cost为0，水平changed类型把名义dx加14×sign(dx)，纵向changed不支持。对静态source Arc-Net候选i和target Net-Arc候选j：

```text
S_i = arc_i + C(next_source_i, d − actual_net_i, target) − C(source,d,target)
      + source_reduced_fee[type_i]
T_j = C(source, d − actual_net_j, previous_target_j) + arc_j − C(source,d,target)
      + target_reduced_fee[type_j]
delta = max(0, min_valid S_i, min_valid T_j)
new = Q64_final + delta
```

actual_net由每类physical change bit选择普通/变化位移。全部值用有符号int32运算，保持原C基准，**没有量化**，也不把每侧向量重新归零。缺候选/invalid不参加min，空侧回退0。本域与Q64修正shape不相交，且所有已检查行旧final=core+geo、correction_eligible=0，所以不存在重复叠加旧median的问题。

## 固定候选数组与winner证书

启动从静态架构一次性预展平`First[208][26]`和`Last[288][24]`，每项为后继/前驱canonical端口、Net type、Arc cost；padding port=−1。源候选总数3968、目标5824，单侧上限实际达到26和24。查询只读这两个固定数组，不走图邻接表，没有队列、递归、路径搜索或多跳扩展。

对全56×208×288=3,354,624行检查普通两端无条件min等于原C。全部通过，min−C直方图两端各只有0；任一不符将拒绝整个固定候选。保存达到普通min的source/target类型各4bit，联合1字节：低4位source，高4位target，布局shape,sp,tp；相同代价保持静态候选顺序中的第一个。winner表共3,354,624B。

若该侧winner类型valid、unchanged、reduced_fee=0，则集合仍含cost−C=0的候选，因此该侧min≤0，其对`max(0,S,T)`的贡献为0。这是**保守的零正修正证书**，不保证signed min恰好为0；未获证也不意味着有正修正。其他changed类型使min更负不破坏证书。两侧分别判断，均获证才整条跳过。

未获证的侧按固定数组计算；遇到candidate≤0可立即返回该侧正部0，否则取完整min。这个早停只适用于当前非负增量合同，不能在以后需要负响应时照搬。原型在每条测试请求后另跑完整有界数组oracle，检查证书和早停结果，61,613条命中记录全部一致，错漏正响应0。

## 已有小样本的结果与读取分布

| 开发评估记录 | Q64 | Q64+axis56 | 增益 | 改善行 | 新高估/原exact伤害 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.694138969 | 98.767067830 | +0.072928860 | 3,468 | 0/0 |
| coordinate均衡1M | 98.524726934 | 98.575603137 | +0.050876202 | 2,812 | 0/0 |
| uniform01前1M | 99.365385951 | 99.366257956 | +0.000872005 | 59 | 0/0 |
| family62完整200k | 95.173826253 | 95.173826253 | 0 | 0 | 0/0 |

每个56形状、包括空组，都保存在各数据集JSON的`by_shape`。原tanh评分器的所有changed恰好等于official improved；另有独立int64绝对误差审计，避免饱和分数隐藏伤害。320万记录含family62与机制样本交叠，不是320万独立盲测。

| 数据 | 命中行 | 双侧winner证书直接跳过 | 实际候选C读取总数 | 每命中均值 | 观测最大 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism1M | 40,000 | 36,355 | 76,831 | 1.920775 | 50 |
| coordinate1M | 20,760 | 17,900 | 55,483 | 2.672592 | 50 |
| uniform1M | 853 | 793 | 1,114 | 1.305979 | 26 |

uniform命中率0.0853%，其中60条需要候选C读取；全部请求平均每条新增0.001114个候选C读取。理论最坏仍是50，不因这批uniform最大26而缩小上界。此计数不含winner/class读取、gate指令和12bit C解码，不能直接外推为平台耗时。

## 文件身份、生产集成与限制

原型为`tools/experiments/axis_endpoint_lazy.cpp/.py`。冻结目录`build/experiments/endpoint-axis-lazy56-v1/`，manifest SHA256：

```text
fe99816705d1fa93f6557f6d2fea3e81e580cb1dc9c98a5ef2381e815823569c
```

合同SHA为`e38187459515ba79d54596698c38fcbf555901debc17ce02708ca952fee758fc`。独立进程峰RSS894,148,608B；原型使用109,025,280B probe cache，winner构建0.159551 CPU秒。这些是离线原型数字，**生产必须复用永久packed C，不能复制probe cache**；位解码、初始化和完整进程RSS/时间仍须实测。新增winner只约3.35MB，另计固定候选和profile/guard。

`prepare_axis_expected.py`将axis响应与已通过生产字节等价验收的Q64合并，逐行重核gold查询字段、Q64值=diag final+Q64delta、axis输入记录和scatter身份。四份expected位于`expected-production-v1/`，manifest SHA为`192926d6ac57a1a013cd03053b90db6113f5ae5b8d4d3a534f58a6a5883f387c`；F62的200k输出SHA与Q64完全相同。它们只用于验收，不能装入运行时作为答案缓存。

生产由runtime负责人独占新宏/header集成，当前Q64与第一平台ZIP不覆盖。该路线尚未证明未知数据无害，也未修复compression过高估；晋升仍要求完整数据、严格整数伤害计数和同包资源/计时通过。
