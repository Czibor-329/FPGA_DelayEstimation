# 端点 envelope：运行时与内存独立审查

2026-11-04；只使用精简仓库。本报告审阅现有C表、端口映射及独立原型，并执行一次已导出8形状向量的无标签去重统计；没有重新训练、运行路径搜索或扩大准确度测试。第一平台ZIP及冻结DIRECT二进制不变。

**结论：v2的8形状S/Tprime可做独立宏集成，优先用uint16 ragged精确布局，从已有packed C派生。整16项向量字典实测没有压缩收益，不能以其支持224形状。** 32形状的双端ragged主体约85.3MB，容量可行但仍需实际启动峰值验证；任何推广形状由独立准确度合同预先定义。本阶段生产试验仅8形状。

## 选定合同与旧目标向量的局限

选定数据为`build/experiments/endpoint-envelope-v2/source_slack.u16`及`target_bellman_slack.u16`，不是同目录旧`target_slack.u16`。形状顺序为`(-1,-1),(-1,0),(-1,1),(0,-1),(0,1),(1,-1),(1,0),(1,1)`；布局`shape,source208,target288,type16`，uint16、小端，INF=65535。

| 表 | 大小 | SHA256 |
| --- | ---: | --- |
| S | 15,335,424B | `5cee4991446c2462649bb525a301c74eabeeee6da91174d9082c7ac91c3c0bce` |
| Tprime | 15,335,424B | `e0090618c638f5bb36e6368824f5b23b46e69748ce75a04dcd180b7007d3275c` |

旧目标方案在`corner_precision_fast::Reader::source`产生的160到达端口向量M上按type归约。虽然其全局min与C一致，但QCOR的inactive码127把部分在旧全局min中不需要的到达状态省去了；“保留全局min”不能证明“禁用原最优类型后仍保留次优类型”。算法agent的v2报告补回3,027,749个缺类型并降低279,477个已有类型，说明不能把旧M视为完整替代代价。

v2改为从**完整最终C标量表**固定组合首/末端Arc-Net。它仍是已有近似模型上的代数响应，不是物理图最短路径证明。

```text
S[k] = min over static source arcs of type k:
       arc.delay + C(next_source, d - net_displacement[k], target)

Tprime[k] = min over target fan-in entries p of type k:
            C(source, d - net_displacement[k], previous_net_output(p))
            + final_arc_cost(p,target)

slack[k] = finite_value[k] - min(finite_value)
response = min over physically valid types of slack[k] + reduced_fee[k]
empty response -> 0
delta = max(0, source_response, target_response)
prediction = existing_final + delta
```

gate固定为：valid、非same-pin zero、上述8形状、`tx-sx==normalized.dx`、原feature20 `geo_excess==0`、两端原profile `change_mask==0`。feature20包含raw端口规范化时的额外hop费用，不只包含block/中央走廊费用；不可自行换一个较宽的几何定义。门外delta严格为0。旧median和forest/LUT继续保留，不能拿envelope替代core或先删原修正。

## 方向、来源及数值约束

- 由`coredata::srcmap`反解canonical160到原架构输入端口。其原`arch::net_type`就是末端类型k；目标前驱输出为`arch::net_from[input_raw_port]`，再经`coredata::dstmap`得到C的target索引。
- 源后继为`coredata::srcmap[arch::net_to[source_arc.to]]`，位移减去同一个原k的dx/dy，不能额外翻方向。
- `q=(dx<0)|((dy<0)<<1)`；源class索引`q*66000+source_site`，目标class索引`(q+4)*66000+target_site`。target class已经执行reverse语义，**不再翻k，不把q再异或3**。
- 必须用原`Features::class_ids()`/`dual150::Context.profile`。远场median的gated类会合并全零类，不能复用来推断近场valid/fee。
- 无效type保持INF，不把旧M的30000 inactive值减base后当有限slack。有限fee按现有profile非负int16转uint16；推荐`adds_epu16`后`min_epu16`，让INF保持INF。全部候选无效时严格回退0，不输出65535惩罚。
- 八个父形状均非(0,0)。首/末端平移后的子形状可为(0,0)，读取C必须保留其`min(coredata::direct, terminal_expansion)`，不能漏掉direct候选。
- 若以后父形状也含(0,0)，需显式加入无Net的本地direct候选；当前16类型公式不能自动覆盖它。方向对称、源目标互换也没有被证明：208/288映射不同且正负方向基础成本不对称，不能直接镜像复用。

## 哪些数据复用，哪些增加

现有`corner12::load_expand`每source只保留`middle=73²×160×2=1,705,280B`与`expanded=73²×288×2=3,069,504B`临时片，最后留下478,842,624B的packed C。旧M分组方案必须在middle被覆盖前处理；**选定v2的S和Tprime均可等packed C就绪后构造，不必增加QCOR资产读取或长期保留middle。**

8形状所需子点均落在x±11/y±13，完全在C的±36范围。原型为了不保留全C，缓存85个union点：208×85×288×2=10,183,680B；生产程序已经常驻全C，这份全局probe副本不需要。已有class IDs、profile、Arc映射与C都可复用。

新增永久数据仅为slack表和用于快速装载的fee布局/少量元数据。不得把15MB/30MB导出文件直接加入余量约5.41 MiB的ZIP；应在启动时从原资产重建。不要把研究原型中的旧T、base_core、完整probe一起带入生产。

## 精确ragged布局与运行开销

从架构源码静态数组核得：

| 侧 | 每端口支持的type数量 | 支持槽总数 | 不同support pattern |
| --- | --- | ---: | ---: |
| 源208 | 9:64个、10:32个、11:32个、12:48个、14:32个 | 2272 | 19 |
| 目标288 | 12:256个、6:32个 | 3264 | 9 |

只保存静态支持槽即可精确省去INF。目标布局`[shape][source][3264]`，按target前缀取6/12项；源布局`[shape][target][2272]`，按source前缀取9..14项。没有每个端口对的字典ID表，前缀、type序号、pattern索引均为小型静态结构。

| 存储 | 8形状 | 32形状 |
| --- | ---: | ---: |
| 源uint16 ragged | 10,469,376B | 41,877,504B |
| 目标uint16 ragged | 10,862,592B | 43,450,368B |
| 双端合计 | **21,331,968B** | **85,327,872B** |

最简单的快速fee布局按28种support pattern及全部5532原class预排16个uint16，未用lane填INF，总4,956,672B；这是保守上限，可后续按source/target class范围减小，首版不依赖这种优化。ragged表每次仍可load16项：不足16的lane由fee INF屏蔽，整个数组末尾至少加15个uint16 guard保证跨尾读合法。使用unaligned load，不能假设任意ragged行有32B对齐。

每个命中查询双端约4次32B向量读取（slack与重排fee各两次），另有双端原class ID/变位mask读取、两次饱和加及水平min。它不是“一次gather”。当前主pipeline向量化8个查询；近场门稀疏时可先判断8-lane active mask，再只对命中lane执行沿16类型的SIMD归约，避免为了8个查询发32次分散gather。标量尾部必须调用同一gate及response函数。

## 启动计算及2GB峰值

静态target fan-in为5824条，source Arc-Net为3968条。8形状额外构建约9,691,136次Tprime候选加/min和9,142,272次S候选加/min；32形状分别38,764,544和36,569,088次。另有每行min归零、填充和C的12bit解码。没有在线路径长度循环，但RAM派生绝非零初始化成本，必须计入完整进程CPU。

以已测DIRECT峰值1,821,552,640B为参照，8形状ragged+保守fee布局增加26,288,640B，32形状增加90,284,544B；简单相加约1.848/1.912GB，仅是容量预算。若置于2MiB对齐arena，还要计入取整、guard及其他临时对象；不能以此取代实际RSS。

**推荐生产顺序：**原有C/V/H/ring就绪并释放V/H输入表后，分行构建最终ragged表，16项临时累加器直接压入最终布局。不要先分配完整dense再复制为ragged：32形状dense双端122,683,392B与ragged85,327,872B同时存在，会在当前1.821GB基础上超过2GB。

若为减少重复C解码而缓存，最多缓存单source的union点，再释放/复用。对`abs(dx)<=4,abs(dy)<=12`的224非零形状，准确union为939点；全208源probe为112,499,712B，单source仅540,864B。源构造可按静态后继source分块更新父source累加器，目标构造可逐source复用缓存；无需长期持有全probe。该224集合的双端uint16 ragged本身已达597,295,104B，即使优化临时内存也无法塞入当前稳态余量；不能只解决初始化峰值后宣称可部署。

若扩展位移超出`|dx|<=26,|dy|<=24`，某些`d-net_disp`可能离开C±36窗口，必须重新定义并验证从现有ring/V/H得到的子值。不能越界读C，也不能把不同子值近似默认为当前v2等价。

## 整向量字典：实测否定

一次无标签分析由`tools/analyze_envelope_dictionary.py`完成，证据`build/experiments/endpoint-envelope-v2/dictionary-stats.json`。CPU1.283s、分析进程RSS187,256,832B；未加载gold或评分。

| 结果 | S | Tprime |
| --- | ---: | ---: |
| 原向量行数 | 479,232 | 479,232 |
| 全局unique 32B向量 | 466,720 | 467,516 |
| 全局dict+uint32 IDs | 16,851,968B | 16,877,440B |
| 分shape dict+uint16 IDs | 15,940,032B | 15,920,736B |
| 原dense | 15,335,424B | 15,335,424B |
| 有限slack最大值 | 503 | 529 |

两端字典交集为0。两种字典布局都比dense更大，且增加依赖读取，故不采用。联合64B向量的unique至少等于S的466,720，已经排除uint16全局ID；按root要求不再计算无意义的联合字典。8形状的值域或重复率都不能外推成更多形状的容量保证。

## uint8 clip的单调性与限制

作为**另一个有损候选**，可把所有有限slack替换为`min(slack,255)`，保留静态support及物理invalid状态，fee不变。每个有限候选成本只减不增，因此同一valid集合的min只减不增，双端max亦只减不增：`0<=delta_u8<=delta_u16`。最终`existing_final+delta`位于未修正与uint16修正两者之间。

该证明要求：原gate不变、没有uint8加法溢出（先扩为uint16）、empty集合仍按同一规则回退0、INF独立表示。ragged只存静态支持的有限槽时，255可以正常表示截断值，invalid由fee INF处理。**不能把255同时当有限值和INF**，否则删除一个原有限候选可能放大min，单调性失效。

响应弱化不等于准确度不变；必须重新按相同数据/分组验收。若某一已测行的uint16候选相对旧预测已证实无伤害，那么区间内的uint8预测也不会增加该行绝对误差，但这不证明未见数据无伤害，也不保证保住全部增益。uint8双端ragged为uint16容量的一半，32形状42,663,936B、64形状85,327,872B；只在独立准确度结果支持后考虑，首版仍使用无损uint16。

## 集成前后应保留的验证

构造后的8形状S/Tprime必须与上述两份导出表逐项一致，包括INF、min归零和来源类型；不能只比较min或checksum。普通全valid/零fee profile响应0，all-invalid empty响应0；覆盖四象限、零轴、负向target反向class、direct子点和scalar尾部。按同一v2 prototype的`max_both_fee`逐行核对门、delta及最终预测；门外、invalid、same-pin输出不变。

1M小验证采用已登记开发数据，严格2e9 RSS、单线程及完整输出对齐；宏开关独立记录，CSV开关不与模型效果混淆。完成构造、逐值和小验证前不做PGO或大基准。第一平台包不因此替换，扩大shape及任何clip均另行登记并验证。

## v3 结构32形状的增量预算

v3结构集合为原8邻居，加四象限的(4,12)、(2,4)、(4,2)、(8,4)、(8,16)、(12,8)。从静态Arc/fan-in支持集合按`arch::dx[k]!=0`筛选，源横向support总和为1136，目标为1632，恰为各端普通支持的一半。changed纵向与ordinary完全相同，可复用普通槽；只有横向需要额外值。

| 持久表 | 32形状字节 |
| --- | ---: |
| 普通S/T ragged | 85,327,872 |
| changed横向S：32×288×1136×int16 | 20,938,752 |
| changed横向T：32×208×1632×int16 | 21,725,184 |
| 四表合计（不含guard） | 127,991,808 |

以DIRECT已测RSS1,821,552,640B加上述表、保守28种pattern的fee表4,956,672B、5532个change mask11,064B及四表各15个int16 guard120B，粗计1,954,512,304B，距2e9仅45,487,696B。索引、profile初始化scratch、分配器、代码和页对齐还需计入；这不是RSS保证。构建必须直接读已就绪packed C、逐行写最终ragged，不能保留完整dense或额外union C副本。普通与changed数组同时作为最终存储允许，不能再另有大中间导出向量。

v3的值是`candidate_absolute - original_C`，允许负数，32shape已导出范围[-209,668]；INF为32767。不能直接复用v2无符号饱和加法。保守首实现应将选中int16符号扩为int32，物理invalid和静态不支持显式设为大正哨兵，再加fee并归约；empty仍0，最终按合同max(0,S,T)。若以后改为int16归约，需启动断言所有有限`value+fee`均在int16内，并在加法前后处理INF，不能让32767+fee回绕成最小值。

最远changed子点可到x=±36、y=±28，处于当前C边缘；有符号运算后先检查域，再转size_t索引。该预算不证明更大集合可容纳，不推广成224形状承诺。v2本轮只实现8形状与无changed gate，v3必须独立逐槽及逐行验收。

## v2可选生产实现与小样本验收

实现位于`src/components/endpoint/envelope_runtime.hpp`，`src/ring/estimate.cpp`仅在`RING_ENDPOINT_ENVELOPE`下构造并在原median/forest最终值之后加delta。默认数值路径不变。没有新增资产，启动直接读已构造packed C，查询不调用物理hop或遍历Arc。生产`features.hpp`的ClassProfile只有summary字段，因此启动对原class首个物理代表生成fee，并逐class检查valid/change mask与既有Context一致；没有改动旧profile布局。独立测试oracle使用诊断`features2.hpp`的16网字段。

`build/experiments/endpoint-runtime-v2b/manifest.json`记录非PGO编译、全部依赖/编译器/资产/参考向量哈希；三个DIRECT宏开启，CSV快路关闭。首轮`endpoint-runtime-v2`在编译时发现上述profile接口差异并失败，未执行；保留记录，不复用其目录。最终实验binary为2,608,200B，SHA256 `decd6ea311eb0d23caee99cd38bfb573b0d361485ca56f2ce63cc82bcfc5257e`，没有替换已冻结第一平台包。

`tests/endpoint_envelope_equivalence.cpp`对两个独立dense导出共15,335,424个u16逐槽一致（包括INF），479,232对普通min等于C。24,576个确定性门控查询含1,197个正响应通过；批长0/1/7/8/9/255/256/257/512、invalid/zero/压缩不符/额外geo、不支持端口、边界profile、末端可读32字节+保护页、全INF、饱和及零fee均通过。测试RSS1,257,934,848B、线程1。实际共享support为23种，持久表与fee/mask合计25,414,644B。

| 完整新进程的小样本 | uniform开发1M | family0机制200k |
| --- | ---: | ---: |
| 准确度 | 99.36420406580643 | 97.2951853502281 |
| 改变行数/绝对误差变坏 | 15 / 0 | 22,705 / 0 |
| 每行old+v2 max_both_fee核对 | 全部一致 | 全部一致 |
| 全进程CPU秒 | 5.429352 | 5.578979 |
| 初始化CPU秒 | 5.355315186 | 5.546708777 |
| 其中envelope构造CPU秒 | 0.070565694 | 0.077319040 |
| 查询CPU秒 | 0.066084480 | 0.024507766 |
| 峰值RSS字节 | 1,847,021,568 | 1,846,980,608 |

运行及逐行证据分别在`build/eval/endpoint-runtime-v2-u01-1m/`、`build/eval/endpoint-runtime-v2-family0/`的`summary.json`与`prototype-equivalence.json`。核对工具`tools/check_envelope_runtime.py`绑定gold、诊断、crosscheck及v2 delta哈希；uniform还绑定后补的严格crosscheck文件。uniform门外999,877行均不变；family0第130653行331+261=592（gold641），第125001行188不变。两次线程采样均1、无子进程；完整进程包括所有启动和输出，不是只测query。输入/资产哈希会预热文件缓存，且本版未PGO，不能外推平台冷缓存72秒或比较成最终速度回归。

另在`build/eval/endpoint-runtime-v2-gates/`运行31,744条same-pin及37条fast-invalid fixture，后者实际记录1条invalid，两份输出与fixture一致。fixture用于回归而非未知准确度真值依据；合计31,781条，RSS不超过1,847,021,568B、线程1。

## v3-32可选集成与验收

同一头新增`RING_ENDPOINT_ENVELOPE_V3`，与`RING_ENDPOINT_ENVELOPE`同时开启。每个进程只构造所选版本的一套表；v3普通表为int16，changed表仅保存横向支持槽，各表直接由最终packed C构造，没有dense或union C中间副本。v2宏仍保留8形状合同，默认未开启envelope时原模型路径不变。

每个23种support pattern有固定32字节shuffle，把最多8个横向changed槽展开到原16槽位置；每(pattern,class)保存uint16的changed-lane mask。查询据此选择ordinary/changed，随后int16符号扩成int32、fee无符号扩成int32再相加；fee INF显式屏蔽为1,000,000，空集合返回0，双端取max(0,S,T)。横向±14方向由原net type决定，target仍用q+4原class；普通min等于原C的1,916,928行在构造时全部断言，因此无需额外逐query consistent表。gate只把v2的changed拒绝替换为该固定选择，形状扩大为预注册32项。

四表带guard为127,991,896B；fee、class mask、changed-lane mask及shuffle后实际持久新增总计132,329,720B。H changed每端加7个int16可读guard，普通每端15个；未使用槽由fee INF屏蔽，不能因为被mask而省掉尾部真实可读内存。仅审计测试程序加载独立四份dense参考，它与生产进程分开运行。

`build/experiments/endpoint-runtime-v3-32b/manifest.json`绑定最终依赖、GCC、资产与四份prototype SHA；首轮`endpoint-runtime-v3-32`因编译期丢弃分支仍进行非依赖指针类型检查而失败，仅调整读取接口为void地址，未运行。最终为O3/AVX2、三个DIRECT宏、两个envelope宏，CSV关闭、无PGO。binary 2,620,488B，SHA256 `2be77912e23e6e5819766b6d50035af106cf10c6d7f41931f21873de81d25176`；比冻结DIRECT原始binary多77,824B，尚未打新ZIP。

独立审计逐槽比较122,683,392值全部一致，含757,777个负changed槽，值域[-209,668]；1,916,928普通min全部等于C。24,576个门控/标量/批尾查询通过，其中738个正响应；signed reducer单测覆盖全invalid→0、负min保留、668+32766=33434的int32加法及无效负值不参与min。测试进程RSS1,257,963,520B、线程1。

`tools/validate_envelope_v3_runtime.py`使用已预先完成的expected manifest SHA `051774db6a77a32f5b77c38266dd10a2a3791ee8548a2443905f2c1e50440874`，分别启动四个完整生产进程；所有3.2M行CSV均全SHA及逐字节相等。证据在`build/eval/endpoint-runtime-v3-32-development/manifest.json`及`runs/summary.json`。

| 开发集 | 行数 | 准确度 | 全进程CPU秒 | envelope构造CPU秒 | 查询CPU秒 | 峰值RSS字节 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| mechanism-balanced1m | 1,000,000 | 98.62432601605789 | 5.757633 | 0.496328316 | 0.059199636 | 1,953,607,680 |
| coordinate-balanced1m | 1,000,000 | 98.46935266400287 | 5.963298 | 0.491768435 | 0.067567243 | 1,953,611,776 |
| uniform01-1m（两列请求） | 1,000,000 | 99.36448180354449 | 6.206058 | 0.547530787 | 0.079653295 | 1,953,615,872 |
| family62-full200k | 200,000 | 95.27156728514485 | 5.802240 | 0.506598748 | 0.023020929 | 1,953,603,584 |

四次均线程1、未观察到子进程，最大RSS距2e9为46,384,128B。结果验证集成与原型一致，继承原型在这些开发行上的0伤害结论；这些数据曾参与机制诊断，不能作为新的独立准确度验收。初始化数字包含既有大arena展开，完整CPU包含启动/查询/输出；缓存已由哈希等读取预热且本版无PGO，不能换算平台时间分。源码在该轮后冻结，由主任务串行安排PGO、规模计时及新的独立验收，第一平台ZIP未改。

## 固定Q64候选合同

后续授权的独立`RING_ENDPOINT_ENVELOPE_Q64`保留原32形状前缀，按固定顺序新增水平轴±2/±4/±10、垂直轴±2/±4/±12，以及四象限(1,2)/(2,1)/(1,4)/(4,1)/(4,4)，合计64项。全部结构预注册项都保留，没有按标签挑选任意shape。它与`RING_ENDPOINT_ENVELOPE`同时开启；无需V3宏，旧V3宏仍可构建无损32。

每个有限原始差额G先检查`G>=-256`，不满足时拒绝候选；然后`q=min(floor(G/2),127)`存int8。C++显式实现为`G/2-int(G<0 && G%2!=0)`再cap，避免负奇数向零截断。-128是合法finite q，静态缺失类型不落盘，不使用任何int8 INF哨兵。普通/横向changed ragged共127,991,808B，与int16的32形状相同；普通两端各15byte、changed两端各7byte guard，加上不变的fee/class/lane-mask/shuffle，持久总量为132,329,676B。

Q64查询加载普通16字节及横向8字节，用byte shuffle扩展到普通槽，符号扩为int16后按原class change选择，再精确还原2*q∈[-256,254]。后续fee加法和min全部是int32，invalid仍由fee的独立INF屏蔽。生产不构造或持有原始dense、解码i16副本或另一个32形状模型；仅离线自测读取参考i16视图。

Q64参考manifest SHA `41794dffc08dbf9be0d39a576932201ef05f439be06cbb6acb7dc6f64c424d6c`，对应`build/experiments/endpoint-envelope-v3-64-q2clip127/manifest.json`；预先生成的3.2M expected manifest SHA `04fda6648ba133d8c518f8c6d0cefe649cfcd180740f46092b5ba22352c79bf0`。该候选是有损新模型，不能称为无损32的等价压缩。相同64形状和gate下每个有限Gq≤G，可推出0≤delta_q≤delta_exact64；这不意味着相对32形状逐行相同，也不保证保留其全部收益。

## Q64生产验证结果

独立静态审核确认shape顺序、floor/cap/下界拒绝、i8符号扩展、byte shuffle和15/7byte guard均正确。静态横向支持最少源3槽/目标2槽，没有空行在尾端引发读取的问题。`build/experiments/endpoint-runtime-q64/manifest.json`记录非PGO/CSV关闭的编译、依赖及参考SHA。生成binary为2,620,488B，SHA256 `f64220a526459af689b0357bea021f8f96b360a1eec81562a104bdd17d361c67`。

全表测试对245,366,784个重建i16值逐槽一致，3,833,856个普通min均等于原C，含1,075,180个负changed槽。构造实际检查的原G范围[-209,668]；24,576个门控/批尾查询含767个正响应全部通过。量化单测显式覆盖-257拒绝、-256/-255→-128、-209→-105、-1→-1、上界cap和整数加法。独立测试RSS1,258,061,824B、线程1；生产新增数据132,329,676B，与计算一致。

`tools/validate_envelope_v3_runtime.py --candidate q64`对4份预注册expected逐字节核对，3.2M全部一致；完整证据在`build/eval/endpoint-runtime-q64-development/manifest.json`和`runs/summary.json`。查询CSV、label及expected均仅用于离线验收，不进入初始化表生成或推理。

| 开发集 | 行数 | 准确度 | 全进程CPU秒 | 峰值RSS字节 |
| --- | ---: | ---: | ---: | ---: |
| mechanism-balanced1m | 1,000,000 | 98.69413896920112 | 5.595285 | 1,953,587,200 |
| coordinate-balanced1m | 1,000,000 | 98.52472693410787 | 5.565421 | 1,953,595,392 |
| uniform01-1m（两列请求） | 1,000,000 | 99.36538595065517 | 5.714408 | 1,953,599,488 |
| family62-full200k | 200,000 | 95.17382625287233 | 5.625850 | 1,953,583,104 |

全部运行采样线程1、无子进程，最大RSS余量46,400,512B。envelope构造CPU为0.880340160–0.896446244秒，完整初始化CPU为5.494361374–5.644109651秒。这些结果继承固定Q64原型相对旧baseline的0伤害，但family62比无损32的95.271567低约0.097741分；有损tradeoff保留记录。四个完整进程的CPU因既有展开耗时波动而不能用于断言Q64比无损32更快；它也不能外推平台分。当前仅冻结实验源/二进制，后续PGO+CSV合并、规模计时、独立准确度验收与新ZIP由主任务统一安排，第一ZIP仍不变。
