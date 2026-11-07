# L120之后的两条有界代数假设

范围仅为精简仓库现有分组报告、已暴露小样本与源码。没有读取新uniform标签。下述方向选择已经使用完整C/M分组损失，因此后续同数据收益只能称开发回归，不得因原metadata有TRAIN/CAL/DEV字样改称独立盲测。

截至本轮，Q64完整C1B为98.523046040（原98.428425407），完整M100M为98.701142841（原98.266286646）。L120只有既有3.2M开发expected结果，完整C/M收益尚未实测；不能把Q64最差组都视为L120剩余最差组，尤其(0,±24)已被A56/L120覆盖。

## 排名1：完整小矩形覆盖，固定L588

使用现有`q64-coordinate-full1b-groups/group_scores.csv`，只对报告中的组统计再聚合：`|dx|≤8、|dy|≤16、非zero`且不在L120的468个可能形状，在C1B中实际出现432种、2089坐标组，共83,560,000行。当前分数97.809613961，under 7,654,539、over 0，exact 75,905,461，C1B总分损失贡献0.183028657；Q64对这些行改动0。它们与L120形状不相交，故L120在这些组仍是同一预测。这不是可回收增益的承诺：剩余误差可能包括内部位置约束，端点响应未必修复全部。

强低估例包括`(90,313)→(84,299)`、shape(-6,-14)、59.732079分、31,677/40,000行under；`(16,84)→(19,71)`、shape(3,-13)、66.694365分、26,036行under。所有这些组均无over。相同新域在机制500实验中没有任何新增shape，不能声称该扩展改善M。

固定配置保留L120原120项，再按dx从-8到8、dy从-16到16追加整个非零矩形中未注册的项：560矩形shape与L120交集92，故并集588、增量468。不按标签删除空组、不选获利子集、不扫描边界。source/target还是每侧固定26/24个预展平Arc候选，single-layer Arc+C_child代数、无路径搜索、队列、递归或多跳扩展。

新矩形的ordinary/changed child最大|x|32、|y|28；连同L120原域仍在现有C±36范围内。`|dx|≤8`不会进入原median活跃区，raw canonical端点也不可能以这种dx跨过宽14中央block。仍保留actual_dx==model_dx和geo_excess=0的正式gate，不用这些几何推导偷删检查。

### 冻结执行合同

- 先登记全部588形状，再读诊断/标签；ordinary两侧min必须对全部588×208×288=35,223,552行等于同一个原C，任一不符拒绝整个配置。
- winner按原静态候选顺序取首个min，source低4bit、target高4bit；原120项winner前缀必须逐字节不变。
- signed差额、valid/change/fee、empty→0、winner证书和≤0早停完全沿用L120；每条命中另用完整固定数组oracle核对，不把单个winner证书误称signed min=0。
- 对所有命中诊断断言原median inactive且frozen final=core+geo；若新域存在旧修正重叠，整个本次配置拒绝，不在看到结果后临时改变组合政策。
- 候选预测是`frozen final + exact588 delta`，替换L120 delta，不叠加。M和family62预计逐行完全不变；严格断言并保留结果。
- 同一既有M/C/U各1M及family62完整200k每套只生成一份候选结果与expected，逐行核请求/diag/旧CSV身份。比较L120和冻结baseline两组，分别报官方分数与int64绝对误差伤害、原exact伤害、新over和全部588 shape（含空组）。不以训练分选模型，不重复5次运行。

无标签规模预估：2745个离线probe point、328,872,960B probe，winner35,223,552B。按L120峰增量估计离线约1,145,944,064B，已向root通知超过1GB。生产必须复用永久packed C，不能保留probe；相对L120只winner增加28,035,072B，另计shape/offset小表和启动峰值。全域winner约1,384,255,488次候选更新，是L120的4.9倍；这不是唯一读取次数，也不是启动秒数外推。U命中率、读取分布和实际CPU必须实测，不能仅凭内存可容纳晋升。

root已批准这一固定配置的离线原型，目录`build/experiments/endpoint-lazy588-exact-v1`，CPU4低优先级；共享生产源码和L120依赖不改。初始化原型CPU不是平台时间。本地只报一次真实CPU/同输入speedup，100M平台约12s仅筛选参考；1B平台72s才对应96分，须实际1B回执。

### 单次离线执行与归档结果

2026-11-04已按同一588项合同执行一次，全部35,223,552行ordinary两侧closure通过，L120 winner前缀逐字节相同；720,133条命中记录的有界evaluator与完整固定数组oracle一致，证书漏正响应0。所有实际命中行原correction inactive且frozen final=core+geo，没有触发旧修正重叠拒绝条件。

| 数据 | L120 | L588 | 相对L120改善行 | 严格abs伤害/原exact伤害/新over |
| --- | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.775083294 | 98.775083294 | 0 | 0/0/0 |
| coordinate均衡1M | 98.577283901 | 98.674081725 | 5,572 | 0/0/0 |
| uniform01前1M | 99.366283394 | 99.369814271 | 266 | 0/0/0 |
| family62完整200k | 95.271567285 | 95.271567285 | 0 | 0/0/0 |

C提升0.096797824分、U提升0.003530877分；M和family62的delta及最终expected CSV均与L120相同。对冻结原baseline的严格伤害、原exact伤害、新over也全部0。每个588 shape（含空组）已保留，不能据本轮结果删shape再声称同一个注册候选。

C命中131,240/1M，118,169双侧winner跳过，候选C读取243,546次；U命中8,893/1M，8,464双侧winner跳过，读取8,026次（0.008026/全部query），观测最大50。M/F62读取数与L120完全相同。无实际空侧或signed负响应；full oracle和signed实现保留，不把未观测负值当成理论不可能。

离线实际峰RSS1,146,105,856B，包含328,872,960B probe；winner构建1.44241 CPU秒，query加完整oracle0.437838 CPU秒。这些不是生产init/query测量，不能从中推断同包或平台速度。

冻结prototype manifest SHA256为`729e8ad6b371546077abeeb6adfa4c256e3d161547e012ba9d4e1797a235db2f`；contract为`ffd159ee107b8507cdb02701f35899490b963acde29b943db8a6299b72937135`；winner为`c9153b06e5548124e8f512b0442afb73f27c7db3d1b7f0367e624e161e64163a`；responses为`279d6b3ed335af7a837b8b2f6457cb6827f1dbab70429423e5287e97f29fb415`。

`prepare_lazy588_expected.py`只合成一次各数据集的expected：逐行重核gold、冻结baseline和L120 CSV的请求字段及值，核diag/scatter/所有delta SHA、gate外不变和int32范围；重新按int64绝对误差核对两组比较。目录`expected-production-v1/`，manifest SHA为`7e5f0ddad8a9537f1a39071a7d7f90bf5b212dd387150769b97670d866d588aa`。C expected SHA为`d92864d004fe977f19fbe77abec706e7713e8e49a61f04f0073faa05dbfd7835`，U为`da2be626803d647b03c0cf70f80f68bc34d93a949bade21e83fba610085523b8`；M/F62沿用L120输出SHA。

按root最新两小时综合目标，本候选在expected身份核验完成后停止重任务并归档，**暂不生产集成L588**。优先现有CSV、L120和固定LUT候选及平台100M反馈；下述宽shape继续只保留协议，没有扩展执行。

## 排名2：固定8个宽shape的按侧域检查（仅协议）

固定考虑(±16,±24)及(±24,±16)全部八个有向shape。已有Q64完整M报告中，这些raw shape有320个姐妹组、8M行，分数97.933145047，under 791,909、over 395,115，总M损失贡献0.165348396；C只有6组240k行，损失贡献0.000968864。以上都是raw shape、尚未projected/geo gate的统计，不是实际可修正命中量。高损失的family142(16,24)、167(24,-16)已暴露，因此后续不能称独立验证。

普通Net child满足|x|≤34、|y|≤36，仍可读C；问题是少数水平changed候选可令child x超±36。现L120用全域shape边界避开它们，限制过于保守：例如family142源在block左侧、目标在右上开放带，正向changed会缩小child dx，反向ordinary也在域内，实际可能无需任何越界读取。

可预先为每shape建立`bad_changed_type_mask`，标出changed后child越界的水平type。查询某侧若

```text
valid_mask & change_mask & support_mask(port) & bad_changed_type_mask != 0
```

就把该侧**整体**正响应退回0，或者先凭原winner证书证明该侧≤0。不能只忽略越界类型后对剩余项取min，那会把约束集合缩小并人为抬高预测。其他侧独立处理；所有实际读取仍在C域内、最多26+24次，signed费用合同不变。

普通closure仍须全8×208×288=479,232行通过，winner约0.479MB；不读取/生成新资产，query只增加固定几何gate和几次mask交集。必须报告每侧域回退次数和各姐妹覆盖，不能把回退当0误差或默认改善。

这八个shape会与旧median/forest重叠，所以不能沿用`old+response`。一个需要单独登记验证的政策是：response≤0时保持old；response>0时取`max(old_final, core_plus_geo+response)`，避免重复叠加已有校正。这改变了组合语义且输入组已有大量over；只有正响应并不能证明不会伤害。必须用完整八形状、所有姐妹及U分组检验，保留所有伤害，不根据结果删除某个象限。

此方向仅为静态协议，未注册执行、构表、拟合或测试。它的优点是潜在M覆盖和很小winner内存；风险是旧修正重叠、域回退削弱以及普通C闭合尚未核验，因此排在L588之后。

## 为什么不立即修改compression收费

当前最差C组既有compression主导over，也有端点约束主导under。比如`(75,348)→(90,349)`仍59.173169分，32,583 over而106 under；另一个非compression(-6,-14)组却31,677 under、0 over。不能统一减292，也不能把“未经压缩的C+gap”当合法物理路径上界。将旧预测与另一个理想化C取min，可能新造低估；固定首/末逃逸加中间C也没有证明中间路径留在合法开放带。现阶段没有足够代数证据为这种降值修正登记执行。
