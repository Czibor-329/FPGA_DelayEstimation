# 近场位置修正：特征合同与实现预算

2026-11-04。仅使用`D:\project\RD_EDA_minimal`。本阶段导出无标签的架构特征、验证训练/未来推理合同；没有把未证明有益的修正并入生产程序，没有在线实际路径搜索。现有DIRECT源码保持冻结。

**当前结论：两类方案均不晋升。** 单端加法表、两个CART候选、2/4棵CatBoost候选未取得三套开发留出集的稳定收益；block-cross表仅改变coordinate TRAIN，所有CAL/DEV及uniform均无改变。本轮到此停止近场模型试验，不把训练分组的局部改善视为泛化证据。下文保存精确合同、失败条件与实现预算，便于复现已完成实验。

## 已确认的两类相反误差

mechanism family0固定`dx=dy=1`，8个平移位置对相同25,000端口对输出逐元素相同，gold随位置改变；最差`(109,548)->(110,549)`有10,032项低估，最大310。原近场median未启用，当前四树没有绝对y/板边特征。这里需要位置相关、端口相关的修正，不能只调整全局偏置。

coordinate group12459的`(75,348)->(90,349)`却主要高估。对无需额外hop归一化的规范端口，代码分支可确定：

- `gx[75]=584`、`gx[90]=682`，两端同一偶数50行带，且`gy[348]==gy[349]`。
- `fast_geometry.hpp`的crossing条件成立，`dx=15-14=1`、`dy=1`、`geo=98+292=390`。SIMD `Topology::normalize_batch`执行相同变换。
- `arch_data.hpp::blocks`在行300..349、列76..89设置`hc=true,hcost=292`。`routing::hop`对跨该条带的水平网跳过14列并明确加292；这不是一个任意拟合常数。
- 行350不属于这条闭带，但行550已在芯片外。代码当前没有比较“贴近水平开口”与“直接跨闭带”的竞争。绕到350是否为某端口对的最优方案仍以离线gold为准，不能据此把292整项删除，也不能只删292而保留压缩后的dx=1。

这要求新修正允许正、负两种残差。`max(0,A_s,A_t)`与现有`Bin.add`的`[0,128]`截断均不能作为新合同。

## 可直接复用的架构信息

`endpoint_distill::Features`的原class key包含16种net的`实际dx,实际dy,reduced_fee`，invalid net有独立标记。现有`endpoint-median.bin`为1,593,216字节，即5532类×288端口。`features2.hpp::ClassProfile`可从同一架构得到每net的`valid,displacement_change,reduced_fee`；只计算单条net几何，不调用路径求解。

必须使用原`Features::class_ids()`。`endpoint_gated::Classes`会把旧远场median全零类合并成0，因此`gated.ids`和source-word低16位不能代替新的近场物理类别。v1的`max_fee/min_fee`也不足以恢复最小正fee：短网跨9 gap的18可能被长网跨9+78的174覆盖。

正式无标签合同位于`src/components/endpoint/near_features.hpp`，没有被生产估计器include。`tools/export_near_features.cpp/.py`导出与现有训练CSV同列序的完整profile及5532项compact map，并记录依赖、编译器、二进制与输出哈希。

```sh
python3 tools/export_near_features.py \
  --out-dir build/experiments/near-feature-contract-v1 \
  --reference-csv build/experiments/accuracy/development_profiles.csv
```

输出目录必须新建。程序先验证上下开口、row550不可用、invalid/identity gate等关键用例，再导出；wrapper要求CSV与既有训练CSV逐字节相同。完整profile只用于训练/选择特征，最终推理只应保留实际模型使用的字段。

实际核验已通过，记录在`build/experiments/near-feature-contract-v1/manifest.json`：5532类CSV与训练原文件逐字节一致，SHA256为`23bd60b054e39e2e0f7f2100ac9245404e5ffa6cec30a9d2727fcca1b842b196`。生成的`profile_map.hpp` SHA256为`831ea36b13a83311f11979f718e4866dfe10d0f9b18126bc3f08b8e9922cdf65`。GCC 15.2的`-O2 -std=c++17 -mavx2`构建、自测、依赖前后哈希核验均通过；未加载标签或运行路径搜索。算法agent也只读核对了compact profile、open-distance、B表gate及key，与已跑离线实验相符。

## 方案一：端点结构与端口交互的小修正头

首轮`A_s(profile,shape,sp)+A_t(profile,shape,tp)`离线试验仅留下两条非零系数，机制DEV无改善、坐标DEV约-0.000093分。不能据此把约0.5MB的独立端点表晋升。随后离线测试结构特征与源/目标端口交互的小树，保持原全局四树/LUT不变，只学习最终预测的signed residual；这些候选也未通过留出验收。

### Compact profile的确定规则

`profile=8*B+F`，取值0..127，无标签参与：

1. 原class的`sideq&3`决定相对方向。四方向编号为x朝查询方向、x反向、y朝查询方向、y反向；target原class的reverse已经体现在原net字段中，不能再手工翻一次。
2. 每方向tier：0全部有效；1仅最长10/12网无效；2长度2/4网有无效但1有效；3长度1也无效。该方向取最严重tier。
3. 无异常`B=0`；仅一方向异常`B=1+3*direction+tier-1`；多方向异常`B=13`；`change_mask!=0`时覆盖为无invalid的14或兼有invalid的15。
4. `F`由所有valid net的最小正reduced fee分类：`{无正fee,16,18,156,196,292,354,other}`对应0..7。最小正fee的完整数值仍另行导出。

这是一种有意压缩的物理特征，**不是证明5532原class等价为128类**。它会混合多个gap、部分角点和距离状态。训练也可按需选用完整net字段、板边距离、x/y phase，但不应先把所有字段都搬到运行热路径。

### 精确gate与当前训练的区别

已跑的`train_near_tree.py`固定gate为：`valid && !zero && abs(normalized.dx)<=36 && abs(normalized.dy)<=48`，包含所有geometry分支。它使用CART深度8/10两个候选；另测试了2/4棵深度8的CatBoost候选。它们均未部署，精确模型与分数见`build/experiments/accuracy/near_tree_v1b/results.json`及`near_catboost_v1/results.json`。

此前预算较小的门是`abs(dx)<=10 && abs(dy)<=12`，并排除projected block crossing。该门可覆盖family0及部分`dx4/dy12`机制，但不等价于当前宽门，若采用必须重新统计准确度。宽门在现有1M均匀开发样本中约9%量级，而非不足1%；先前独立端点表的额外geometry排除版gate为85,775/1,000,000。

**特征合同：**沿用64列diagnostic原始整数特征；`core_without_geometry=feature2-feature19`。board distance为`min(x,119-x)`与`min(y,549-y)`。新open-distance特征必须复现训练脚本：`lo=100*(y/100)`、`lower=lo-1`、`upper=lo+50`，合法时取绝对距离，非法为999。对已经位于open band的点，这只是同一参考线的距离，不应改成另一种“最近障碍距离”。C++的`open_distances`专门保留此语义。

**预算：**compact class map仅5532B；若启动时构建8×66,000个uint8 site profile，则新增528,000B RSS，无需将site阵列加入ZIP。完整16-net profile约0.62MB，可在初始化从架构重建，不能为几项被用字段把全矩阵都保存到包中。深度8/10普通CART最坏511/2047节点，按每节点约12B的整数导出约6/25KB；实际通常更少。2/4棵深度8对称树的int16叶值仅1/2KiB，另有16/32个split参数。以上为假定整数导出的容量预算，并非已集成后的实测包增量。

**计算量：**compact双端profile为2次masked gather；sp/tp family/channel若不能从已加载word复用，再增加至多2次小表gather。2/4棵深度8对称树需16/32个向量比较、2/4次leaf gather，尚未计入其实际选用profile字段的加载。普通CART不能沿用这个成本估计：深度8/10逐层节点/特征访问最多8/10轮，SIMD分歧也需处理。宽门约9%时，任一8-lane块含active的概率可达约53%，不能假设稀疏gate能免费跳过整批。没有准确度晋升的模型不进入正式性能测试。

**主要失效条件：**端口交互超出树容量；128 profile混合不同gap；路径绕得比单跳10/12更远才遇到障碍；按相同行而不是整个shape/source分组拆分导致泄漏。允许signed residual，并对无支持状态回退0；不能把family0的全低估推广到所有坐标组。

## 方案二：独立block-cross近开口signed几何表

此方案是精确有限特征分类加残差查表，不枚举路由邻居、不拼接真实路径，也不调用`routing::hop`。可独立验证；若与方案一共用，对其eligible行应选择一个修正头，不直接叠加两份学过同一误差的补偿。

### 精确descriptor

坐标均取归一化后的source/target site：

1. `valid && !zero`；两端分别位于`x<76`与`x>=90`；`sy/50==ty/50`且为偶数；`gy[sy]==gy[ty]`。
2. `actual_dx=tx-sx`，要求`normalized.dx=actual_dx-14*sign(actual_dx)`且`normalized.dy=ty-sy`。限制`abs(actual_dx)<=36`、`abs(actual_dy)<=12`。
3. 闭带`lo=100*(sy/100), hi=lo+49`。lower open行`lo-1`仅在>=0时合法；upper open行`hi+1`仅在<550时合法。
4. 对合法open行算`ds=abs(sy-open),dt=abs(ty-open)`，要求`max(ds,dt)<=12`。50行闭带中至多一边能满足；不满足则修正为0，无需比较路径成本。

上/下边界方向为lower=0、upper=1；x方向为`actual_dx<0`。距离8桶为`0,1,2,3,4..5,6..8,9..12,>=13`。actual x跨度8桶为`<=16,17..18,19..20,21..24,25..28,29..32,33..36,>36`；跨带有效跨度本来至少15。C值16桶为`clamp(core_without_geometry/64,0,15)`。

mixed-radix key顺序是`escape_side2,x_reverse2,ds8,dt8,span8,C16`，共有32,768状态。表保存signed int16最终残差，原始大小65,536B。查询`(75,348)->(90,349)`得到upper=350、ds=2、dt=1；`(75,548)->(90,549)`无合法近开口，因此不启用。上下两侧不同：本例upper绕到350的纯gy往返增量为16；lower绕到299为0。该增量只是一个特征事实，不是实际route差值。

C++显式检查`gy[sy]==gy[ty]`；离线Python通过`actual_minus_projected_dx==±14`识别已发生的压缩，原normalization保证其必要条件，因此真实diagnostic行的gate相同。`gap_extra`只作为导出合同的说明字段，未进入本轮B表键或训练。负core先`/64`再clamp0，与Python先`>>6`再clamp0结果一致。

**已完成结果：**`build/experiments/accuracy/block_escape_v1/results.json`记录严格gate覆盖mechanism 0行、coordinate 1960行、uniform 234行；排除全局留出shape后训练1164行。fine表只有2个非零值，coarse表有3个非零拟合值（展开为48项）；分别改变37/89行，全部属于coordinate TRAIN。所有CAL/DEV和uniform输出均未改变。故本轮不接入B表，也不继续扩大表或放宽gate搜索收益。

**预算：**残差表64KiB加少量元数据/代码，RSS可直接使用此表。若为速度启动时构建66,000项uint16最近合法open-row descriptor，额外132KB RSS；总约0.20MB，不把描述符放入ZIP。复用normalization已计算的crossing标志、`abs(normalized.dx)+14`得到actual跨度；active lanes约2次site descriptor gather、1次residual gather，以及桶计算。若暂不缓存描述符，则源/目标site除120和边界运算也只在gate内进行。

**主要失效条件：**同一几何/C桶仍有强sp/tp相互作用；次级gap或boardedge使同一桶的残差符号冲突；没有足够独立shape/位置支持。此时应回退0或增加经过验证的少量结构特征，不能直接统一减292。表只有在分组留出和uniform guard均通过后才能集成。

## 合并与验收约束

- 两方案的数据/模型体积预计远低于剩余约5.41 MiB，但仍以实际ZIP字节数为准；不靠假设压缩率通过限制。
- 原全局预测、合法性、同pin零值和所有门外输出保持不变。门内最终为`max(0,old+signed_delta)`；标量尾部必须使用同一gate和模型。
- 源/坐标组、directed shape分组留出；mechanism CAL/DEV shape在其他开发集出现时也不能悄悄回流训练。未登记的uniform确认与后补0.7B不参与拟合。
- 特征导出与推理逐值等价、模型值域、负修正、上下开口、首/末闭带、scalar尾部均需验证。离线准确度收益不能代替最终同包uniform>99.3、RSS<=2e9、单线程、ZIP<=100 MiB及真实I/O时间验证。
