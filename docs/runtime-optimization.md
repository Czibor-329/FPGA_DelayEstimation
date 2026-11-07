# 运行时性能分析与无损优化候选

分析范围仅为 `D:\project\RD_EDA_minimal`，不读取原仓库。本文记录代码证据、已有本地运行证据和待验证方案；没有开展额外大评测或训练。编写时间：2026-11-04。

## 已有证据

运行环境为 WSL、i5-12400F、GCC 15.2.0。当前源码模型 `compact_forest4::Model` 为4棵深度8对称树，13项特征：`0,1,10,12,13,16,17,33,34,59,60,61,62`。文件中的“原ML16”注释不能用来推断现有模型实际成本。

| 当前已有运行 | 初始化CPU | 查询CPU | 峰值RSS |
| --- | ---: | ---: | ---: |
| frozen，uniform01前1M | 4.841216s | 0.055695s | 1,821,339,648B |
| 本地重编译，相同1M | 5.131270s | 0.084171s | 1,821,474,816B |
| frozen，data_01完整10M | 4.622839s | 0.571844s | 1,821,470,720B |
| frozen，data_02完整10M | 4.769226s | 0.550967s | 1,821,470,720B |
| frozen，data_03完整10M | 4.759005s | 0.553182s | 1,821,470,720B |
| frozen，data_04完整10M | 4.671560s | 0.560433s | 1,821,466,624B |
| frozen，data_05完整10M | 4.712608s | 0.554301s | 1,821,470,720B |

证据：`build/baseline/uniform01_1m.frozen.run.log`、`build/eval/rebuilt-u01-1m/0001-r01.log`、`build/eval/frozen-uniform-dev50m/summary.json`。1M两程序的checksum都是3,019,465,404；字节及评分一致性以root的正式验证记录为准。

五个10M分片查询CPU合计2.790726112s，平均55.814522ms/百万行。仅按查询斜率外推，单次初始化加1B查询约60.5s；这不是完整1B或平台成绩。不能把五次启动时间放大到100次，也不能把1M重编译结果当作可靠平台速度。现有数据仍然说明：构建差异的潜在影响远大于节省0.3s ring载入。

data_01完整10M启动拆分：V加载0.923s、H加载0.446s、corner展开0.692s、V展开1.272s、H展开0.881s、ring加载0.319s。该次查询user 0.454s、system 0.118s，CSV和系统调用成本应计入；不可以用 `/dev/null` 训练时间替代完整I/O评测。

主要永久表尺寸为：V 799,358,976B、H 348,641,280B、corner 478,842,624B、ring 157,427,712B，共1,784,270,592B；2MiB对齐后的arena日志为1,795,162,112B。查询对这些表做随机gather，代码已有256行地址预计算/预取、8行融合求值和MADV_HUGEPAGE。没有计数器证据前，不应声称某个gather已占特定比例。

## 优先级1：恢复可复现PGO构建

新增 `tools/build_pgo.py`，从 `tools/project.py` 的相同编译选项开始：`-O3 -std=c++17 -mavx2 -mtune=alderlake -static -s`。生成与使用profile保持同一源、输出路径、附加选项和工作目录。使用阶段启用 `-Werror=missing-profile -Werror=coverage-mismatch`，不以修正或忽略不匹配覆盖失败。

```sh
python3 tools/build_pgo.py --run-dir build/pgo/candidate-01 \
  --data-role development --train-input build/samples/uniform01_1m.request.csv \
  --cpu 2 --plan
# 代码稳定且由root安排资源后，删除--plan执行。
```

`--train-input`可重复。按 `docs/optimization-plan.md`，允许uniform `data_01..05`、已登记的`build/samples/uniform01_1m.csv`及由`strip_labels.py`生成的对应`uniform01_1m.request.csv`；禁止uniform `data_06`之后和筛选100M参与PGO训练。上例要求root先完成两列样本生成。1M黄金样本需与旁边JSON的来源及SHA256相符；两列样本的`.csv.json`必须指向该黄金样本，golden SHA与原样本JSON及现文件一致，request SHA、行数、字节数与实际文件一致。公开集可补充解析/尾部，但不能代替新分布开发数据。

工具记录源码依赖、编译器、cc1plus、静态liblzma、资产、输入、profile和最终二进制哈希；运行中源码变化即失败。每个训练进程单线程检查、2,000,000,000B RSS上限、默认180s超时，输出到`/dev/null`。训练状态/日志与编译日志均落在新建目录，拒绝覆盖已有目录。受采样间隔限制，线程/RSS检查不是操作系统级绝对隔离；退出后的`ru_maxrss`也必须通过上限。

已验证Python语法、`--help`和WSL `--plan`，实际编译和训练由root串行安排。PGO收益必须实际测量；当前重编译差异可能同时受编译器、代码布局和输入计时波动影响，不能全部归因于丢失PGO。

## 优先级2：删除确定冗余，并按模型特征选择site地址路径

### 后续已实现的优先候选：精确四树合并LUT

准确度分析确认原四树32个split只有26个唯一阈值。利用`kx=abs(dx)/10`、`ky=abs(dy)/12`和`min_x<=max_x`的物理恒等关系，将阈值组合压成`7×6×6×6×2×2×2×2×3=72,576`状态，保存原四树求和后按Q4096规则取整的最终修正。值域为[-8,39]，只需72,576个int8加3字节gather guard；没有训练标签或精度改动。

生成/数学验证由accuracy agent负责，文件为`src/components/forest/forest_lut_table.hpp`及`tools/diagnose_accuracy_forest_lut.py`。初版SIMD实现为`src/ring/runtime/forest_lut_fast.hpp`，由`RING_FOREST_LUT`显式启用；default仍是原树。`tests/forest_lut_equivalence.cpp`以原scalar四树为oracle，穷举全部72,576状态，再检查65,536条实际整数边界/随机特征。模型各字段FNV64必须编译期匹配，负byte以左移24再算术右移24符号扩展；x分区必须包含`dx<=-70`边界。

另已由主流程负责人添加独立的`RING_NO_SOURCE_WORDS`和`RING_NO_SHIFT_PREFETCH`宏。`RING_FOREST_LUT_DIRECT`候选已实现：直接从normalized及evaluate8寄存器结果构造同一key，避免中间feature数组。它严格保留feature0/1不mask、60 inactive=-1、其余所选特征mask0的规则，已由accuracy agent逐项只读审核。两种LUT宏启用时scalar尾部也调用同一表；default仍调用原树。新增量化规则静态断言和可选`RING_FOREST_LUT_TABLE_HEADER`，以避免将更换模型/取整或拟合表的结果错误声称为原树等价。所有候选仍由root统一编译、自测与计时，本文不预判收益。

### 独立、最小的预取改动

删除 `src/ring/estimate.cpp` 中这一行，保持其他预取和批次顺序不变：

```cpp
__builtin_prefetch(compact_arena::base + offsets.s[i], 0, 3);
```

`derive.hpp`的`out.s`现在只保存packed corner的移位0或4，scalar尾部的`d.vs`也是相同含义。它不再是slope表地址。这条指令每行只预取arena起始页，与真实模型记录无关；删除不改变任何取值。h为0和correction为sentinel时的其他预取也可能冗余，但新增分支可能比预取更贵，不与此改动捆绑。

### 当前4树模型可复用已有普通median地址计算器

源site word低16位用于median的gated class，高16位用于森林feature51；不能因为模型没有47/51而直接删除整个源地址gather。正确做法是选择已有的`endpoint_gated::addresses`，它直接从16位gated ids读取median所需类，并只读取correction eligible lanes。

建议主流程精确改动如下；主流程由accuracy agent持有，本分析没有修改它：

```cpp
using RuntimeModel = compact_forest4::Model;
constexpr bool need_source_words =
    dual150::feature_slot<RuntimeModel, 47>() >= 0 ||
    dual150::feature_slot<RuntimeModel, 51>() >= 0;
// source_word_cache仅在need_source_words时resize和填写。
// source_feature_words仍保留零初始化小数组，供同一pipeline签名使用。
size_t correction_vectorized;
if constexpr (need_source_words) {
    correction_vectorized = fused_site::addresses<arch::W * arch::H>(
        normalized, n, gated.ids.data(), source_word_cache.data(),
        correction_sentinel, correction_source.data(), correction_target.data(),
        correction_any.data(), source_feature_words.data());
} else {
    correction_vectorized = endpoint_gated::addresses<arch::W * arch::H>(
        normalized, n, gated.ids.data(), correction_sentinel,
        correction_source.data(), correction_target.data(), correction_any.data());
}
```

配套 `feature-site.hpp` 将source_word加载放在相同`if constexpr`内；无47/51时设为zero。保留已有静态断言与scalar尾部，模型特征变化时自动走旧融合路径。这样减少1,056,000B的额外源word表及其初始化、特征缓存写入和较宽active mask；它不是声称省去所有源site读取。不要以看到未使用的局部变量就断定有运行开销：多数`DUAL_FAST_PUT`分支和未使用gather会被编译器消除，需看最终汇编。

这两个候选分开构建与计时，避免把PGO变化、源码微改和模型变化混成一个结论。

## 优先级3：从第二个端口结束位置处理CSV行尾

`csv_io_packed_query.hpp::next_batch_fast`现在每行先检查两个32B块的换行，再调用`simd_parse_pair`定位两个端口。解析器已经返回第二端口结束指针`p`。正常两列请求中`*p`就是换行，黄金CSV中`p`指向第三列的逗号。

候选实现保留原解析器与边界慢路径：正常固定语法先解析，再对`p`检查LF或CRLF；带第三列时只对`p`之后的短后缀做有界换行查找；无法证明行尾在剩余buffer内时退回现有逻辑。不要用无界`while (*p!='\n')`替换边界检查，也不要改变Row.text指针有效期、From/To原文或无末尾换行支持。

收益针对每行的delimiter扫描，必须在两列请求和含gold delay的三列开发CSV分别测。现有8MiB输入/输出buffer及lookup数字格式已经避免逐行stdio调用；没有证据支持先调大buffer或全面重写输出器。

## 暂不优先的资产改动

`ring_packed_c.hpp`按target/x/y读取残差并逐元素读改写12bit输出，可先把单source残差解为16位scratch，再按x/y/target成对输出3字节，或进一步SIMD打包。额外scratch约1.01MB，资产格式不变；需要逐值校验全部104,951,808项，以及escape顺序、范围、尾部padding和EOF。但当前ring载入仅约0.32s，最多改善这一固定成本，优先级低于PGO和逐行热路径。

当前ZIP余量5,669,058B，不能把永久展开表写入交付包。运行资产已有约699MB原始文件，解压后的大小不能误当ZIP大小；运行arena接近1.8GB，也不宜为了查表速度把12bit/24bit表全部改成32bit。

## 必须保留的校验

1. 每个无损候选与同模型控制版本按行字节比较完整输出；checksum相同不够。包含公开集、same_pin、fast-tails、fast-invalid和明确开发uniform样本。覆盖0/1/7/8/9、255/256/257行、8MiB refill、LF/CRLF、两列/三列、无末尾换行。
2. 保留corner/ring 12bit宽度与guard、arena非负32bit偏移、h packed 3B布局和末尾gather可读性。模型的Q4096对称取整、零值/非法值规则、直接连接min与median有效掩码不可变。
3. PGO与非PGO同源同模型必须输出相同；同一候选使用同一个包和资产，再做严格RSS≤2e9、单线程、ZIP≤100 MiB检查。准确度变更由独立模型评估处理。
4. 计时仅由root串行执行，固定CPU、相同输入和真实输出路径。报告进程完整CPU及初始化/查询拆分；PGO训练和`/dev/null`结果不作为速度成绩。稳定候选再升到100M与完整新1B，平台最多两次机会。
