# L120：120形状全按需精确端点响应

L120是一个独立候选：固定Q64的64形状与A56的56轴向形状并集，删除Q64响应的scale2量化，以现有C表和固定候选数组即时计算精确有符号响应。它不是Q64等价重写，也不是把新delta继续加在Q64+A56之上。生产源码、Q64、Q64+A56和第一平台ZIP仍分别冻结。

本轮已有320万开发记录全部通过，L120相对Q64+A56在四份数据均改善，没有观测到严格整数绝对误差伤害。**L120尚无同包生产耗时或平台时间分；离线初始化CPU时间不能充当提交包时间。**

## 固定合同与证书

形状顺序为Q64原64项，后接原A56顺序，共120个唯一非零形状，完整列表在冻结`contract.json`。没有依据本轮标签删除形状或扫描参数。该集合由先前已暴露的开发数据方向确定；C/M/U现有样本和family62均为开发诊断，不能称独立盲测。family62完整200k与mechanism均衡1M有交叠。

gate保持valid、非zero、注册shape、`geo_excess==0`、实际dx等于模型dx。geo_excess包含端点归一化extra，保持保守排除。所有registered shape不与原median门控活跃区重叠；各命中记录旧final等于core+geo。仍不处理compression高估，也不放宽alias normalization gate。

每侧使用预展平静态数组`First[208][26]`和`Last[288][24]`，总有效项3968/5824；padding为port=-1。没有查询时图遍历、队列、递归、多跳扩展或答案缓存。每条候选是一次Arc加一次现有C查表：

```text
S_i = arc_i + C(next_source_i, d - actual_net_i, target) - original_C
      + source_reduced_fee[type_i]
T_j = C(source, d - actual_net_j, previous_target_j) + arc_j - original_C
      + target_reduced_fee[type_j]
delta_exact = max(0, min_valid S_i, min_valid T_j)
L120_final = frozen_final + delta_exact
```

普通/changed统一减同一个original_C，不重新归零。changed水平Net的实际dx增加14×sign(dx)，本架构无纵向changed。target仍用forward type；反向仅体现在target原physical class q+4。0轴方向按正向取q。费用仅加对应reduced_fee一次，原geo保留；不再加真实hop费或child绝对几何费。所有运算为signed int32，空侧回退0。child在现有±36窗口内，child(0,0)保留直接Arc的min。

完整120×208×288=7,188,480行的普通source/target无条件min均等于original_C。任一不闭合将拒绝整个固定候选。每行保存两个4bit winner type：低4bit source，高4bit target；同价取静态候选顺序第一个。字节布局为`[shape][source][target]`，共7,188,480B。

若winner type valid、unchanged且fee=0，该侧保留代价等于original_C的候选，故signed response≤0，正部可跳过。这不是signed response恰为0的证明。两侧独立获证才整条跳过；其余侧遍历固定数组，发现候选≤0即可停止，因为最终只取正部。本原型同时计算完整固定数组oracle，629,544条命中记录全部相同，证书漏正响应为0。

## 准确度：同时比较两组基线

| 开发记录 | 冻结基线 | Q64+A56 | L120 | 相对Q64+A56 | 相对冻结基线 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism均衡1M | 98.266005710 | 98.767067830 | 98.775083294 | +0.008015464 | +0.509077583 |
| coordinate均衡1M | 98.430435207 | 98.575603137 | 98.577283901 | +0.001680764 | +0.146848694 |
| uniform01前1M | 99.364003819 | 99.366257956 | 99.366283394 | +0.000025438 | +0.002279575 |
| family62完整200k | 85.250908447 | 95.173826253 | 95.271567285 | +0.097741032 | +10.020658838 |

相对Q64+A56，严格绝对误差改善行分别为10,502、2,025、36、26,811；相对冻结基线分别27,370、7,201、140、54,354。四份数据、两组比较的严格abs伤害、原exact伤害、新高估均为0。每个120形状（含空组）保留在各JSON的`by_shape`，不删不利或空组。

L120逐行delta≥Q64+A56 delta，通过恢复量化和上界截断损失获得额外精度；这只是候选数值关系，不能推出未知gold上的全域无害。比如mechanism相对Q64+A56最大增量99，coordinate为127；这些恢复了原q≤127上界削弱的响应。uniform和family62本轮最大恢复量均为1。

## C读取与资源

| 数据 | gate命中 | 双侧winner跳过 | 实际候选C读取 | 每全部query均值 | 观测最大 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mechanism1M | 380,000 | 351,954 | 540,398 | 0.540398 | 50 |
| coordinate1M | 47,680 | 40,357 | 138,824 | 0.138824 | 50 |
| uniform1M | 1,864 | 1,718 | 2,649 | 0.002649 | 40 |
| family62完整200k | 200,000 | 145,275 | 1,262,912 | 6.314560 | 45 |

uniform gate比例0.1864%，仅146条需要候选读取。理论最坏仍为26+24=50次。这是实际有界evaluator执行的候选C读取次数，不是去重后的唯一地址数；不含winner、class、root C读取、gate指令、packed解码及另跑完整oracle的审计读取。每份完整直方图在JSON的`read_hist`。机制与coordinate触发更密，必须分别计时，不能只按uniform平均估测速度。

离线原型峰RSS946,343,936B，其中包括生产不应复制的157,307,904B probe cache（1313个点）；winner构建0.364527 CPU秒。这些只证明小试资源可控。生产必须复用永久packed C；与Q64+A56相比，拟用约7.19MB winner替代约128MB量化向量及其相关结构，精确持久内存、启动峰值和cache影响由独立生产实现实测。不能把内存减少等同时间改善。

## 固定证据与预期输出

原型：`tools/experiments/endpoint_lazy120.cpp/.py`。

目录：`build/experiments/endpoint-lazy120-exact-v1/`。

- prototype manifest SHA256：`d83f56b603c87b2bbb2f613e3320f320920eb5fcf46a9cb6765320f3e09a9cd3`
- contract SHA256：`1c9ba57c88c29b19bae77409dc648be79080e0f4985352da84eb47024bb1f297`
- winner SHA256：`d6b6da776ea8ee3f19f3e507df3a1af1ccc5fc4fbdc19fdb22cea9868e0647d6`
- responses SHA256：`8cbcc82983c813526114625a219deb751126ab9bf97e88c1507f85167be49e79`

`prepare_lazy120_expected.py`将冻结baseline与hash绑定的响应合成4份CSV，完整重核每行gold、baseline、Q64+A56查询字段，核baseline等于diag final、旧组合等于两旧delta、L120等于新response scatter，检查gate外/invalid/zero原样及int32范围。输入记录和所有查询顺序也有SHA绑定。

输出目录`expected-production-v1/`的manifest SHA256：`5c54ed56cc42a81233f189a6d1ec7cb460f634f32a91bacd48db90ee23504345`。

| expected CSV | SHA256 |
| --- | --- |
| mechanism-balanced1m | `bf37a85bf667e029c24087796599cd496beeef0593091a23b69b45e2e08c70ad` |
| coordinate-balanced1m | `3885608690a267e265c12492654cefce94ed550ab6668397c5332d85ac668f5f` |
| uniform01-1m | `8dfd03c7bf542a7a86d9c454c72db07585bde292a0f8c4c6e1628399a6e739d5` |
| family62-full200k | `0f8ff4fc36251084751b573ea36335184a33d73d4086ddb389ce65a6f07e42a1` |

独立`audit_lazy120_expected.py`不导入原型评分器，以CSV值的int64绝对误差复核两组基线，同时单独检查Q64 CSV减冻结值等于Q64delta、Q64+A56减Q64等于A56delta、L120减冻结值等于exact delta；报告显式绑定全部delta与axis contract。原型证据不覆盖、不修改。

后续生产由runtime负责人独占新宏/header实现；只有全部winner及3.2M预期输出等价后，才进入同包完整数据、RSS和实际I/O计时。平台时间分仍待实测，不把本文件的离线CPU数字换算为时间分。
