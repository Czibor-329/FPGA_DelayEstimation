# 两列 CSV 行尾快路：变更合同与验收

2026-11-04。首个平台 ZIP 和 `build/pgo/lut-direct-01/bin/estimate` 保持冻结。候选仅由新增宏 `CSV_IO_TWO_COLUMN_FAST` 启用，修改点为 `src/runtime/csv_io_packed_query.hpp::Reader::next_batch_fast`。没有改模型、资产、归一化或 Writer。

## 精确变更

在原 `while(count<capacity && end_-at_>=64)` 内先调用既有 `simd_parse_pair`，将其结果暂存于尚未提交的 `rows[count].query`，记录布尔结果和目标端口结束指针 `p`。

1. 仅当 SIMD 解析成功，且 `p` 在当前原64B窗口内时检查行尾。
2. `*p=='\n'` 时下一行从 `p+1` 开始；`*p=='\r' && p+1<at_+64 && p[1]=='\n'` 时从 `p+2` 开始。
3. 确认上述完整行尾后才设置 `row.text=at_`、`row.text_size=p-at_`、增加count并推进 `at_`。
4. 否则执行原有两个32B块的换行扫描。原扫描没有找到LF就停止批次，保持本行 `at_` 未消费；若此前SIMD解析已成功则复用其结果，否则沿原scalar parse_pin分支。没有重复解析成功的三列行。
5. 宏未定义时，仍保留原扫描、原解析及原慢路径；没有调用另一个 `next_fast` 中的无界换行循环。

该方案消除常见两列行的独立newline比较/movemask/ctz路径。第一块输入加载可能已被编译器与parser合并，故不能仅按源码行数宣称删除了固定数量的实际load指令；收益以最终二进制完整I/O计时为准。

## 格式与边界合同

| 情况 | 行为与约束 |
| --- | --- |
| 标准两列LF/CRLF | 快路只推进完整行尾；输出仍由Writer统一写LF |
| 三列开发/public CSV | 目标端口末端为逗号，进入原64B扫描；text_size不包含标签 |
| 目标端口后空格/Tab、字段前空格 | 原bounded扫描及既有scalar parser处理；保留原From/To文本 |
| 第三列很长，64B内无LF | 保持原停批/next_line行为，不能把目标端口后缀当下一行 |
| 最后一行无LF | 不接受为新快路行；原next/next_line在EOF返回完整余行 |
| refill边缘，包括CR/LF跨buffer | 仍要求至少64B真实输入；不足则原慢路径处理 |
| count>0且下一行需refill | 必须停批，不能memmove/refill后让此前Row.text悬空 |
| SIMD解析失败 | 原fallback；不消费行、不先增count |
| 坐标非法、同pin、rawZ端口、scalar尾部 | 不改变解析到的Query，模型自身门控继续负责；用既有回归及完整输出比较验证 |

这里继续使用原Reader标注的“valid-input fixed pin grammar”合同；`simd_parse_pair`本身没有完整的任意畸形CSV语法验证。此优化不应被描述成新增了CSV验证能力，不能缩小64B读取余量或扩展到任意损坏格式。

## 必要回归与构建

`tests/csv_tail_equivalence.cpp`使用独立生成的原始整数Query和文本作oracle，同时检查整批返回后的文本指针，以及Writer完整输出字节。`tools/test_csv_tail.py`分别编译原路径、宏路径及宏路径ASan+UBSan，不加载模型资产、不读取标签或确认数据。

- 全部496种架构端口名；1/2/3位坐标；两列LF、两列CRLF、三列LF/CRLF、长第三列、首/中/尾空白、两列/三列最后无LF。
- Reader buffer 64/127/257/4096字节，batch 1/7/8/9/255/256/257；0/1/7/8/9/255/256/257行EOF；另有10,797,871B实际输入跨默认8MiB refill。
- 每配置247个case、655,175行比较；每行核对六个Query字段、text_size对应原文字节与最终Writer输出。
- 小格式回归通过后，使用与冻结DIRECT相同的两列 `uniform01_1m.request.csv` + `data/public/public.csv` 做PGO，保留三个DIRECT宏，额外加 `-DCSV_IO_TWO_COLUMN_FAST`；新目录 `build/pgo/csv-tail-01`，CPU6、训练RSS≤2e9、单线程。
- 最终开发1M真实输出必须与冻结DIRECT完整SHA一致；同时保留public/fast-invalid/fast-tails/same_pin等既有小回归。通过后由root安排新旧交错100M计时，本任务不自行运行100M。

PGO生成和使用必须记录同一依赖hash。改动前CSV头SHA为 `848474b417cc6e4cb9902d36ee3f821b984439aa88de86c932b6c61f8d9efd96`；候选最终SHA及所有测试证据以对应manifest为准。任何后续源变更需重建PGO，不能复用旧profile。

## 已完成验证

候选源码头SHA为`3837cd8f7eb4e3047d34e8e9bde4844881aab475700f5dfbd245fe1d9adce224`。`build/tests/csv-tail-01/manifest.json`确认原路径、宏路径、宏路径ASan+UBSan全部通过上述247个case。源码测试前后hash不变。

`build/pgo/csv-tail-01/manifest.json`状态complete；最终二进制2,542,664B、SHA256为`2b6cbfc98333e8a65a82b5b27bae9f192d1e20ee72324531f16abdf4e667ce2d`。与冻结DIRECT相比，唯一变化的源依赖是CSV头，编译器身份、两份PGO输入及所有资产hash完全相同；额外启用上述CSV宏。两次PGO训练峰值RSS分别为1,821,806,592B、1,821,810,688B，观测线程均1，均正常退出。

`build/eval/csv-tail-validation.json`汇总完整程序的小回归：

| 输入 | 完整输出对照 | 结果 |
| --- | --- | --- |
| uniform01_1m.request，两列1M | 冻结DIRECT SHA `ef20296954364a6d4589ab289626b16f3c88b183ed3a41d17d249036fbcfc184` | 相同 |
| public，三列1M | frozen输出SHA `1f8bfa94a5e9002b22a4b4647c62dc635cb41b1ec6b7acdf4a34e3cfa045687e` | 相同 |
| same-pin-golden | frozen完整输出及golden本身 | 相同 |
| fast-invalid / fast-tails | 对应fixture完整CSV；标签来源未独立核实 | 相同 |

开发1M分数99.36400381882312；五个完整程序小回归峰值RSS为1,821,552,640B，观测最大线程1。审计补充：两个fast fixture仅证明候选输出与固定fixture文本一致，未取得该fixture的旧binary输出身份，也未独立确认其标签是真实gold，故不据此宣称独立准确度或旧新fixture逐字节等价。开发1M、public与same-pin的既有binary完整输出对照不受影响。冻结DIRECT二进制SHA仍为`d94979e5e2cf4d46a0de6b423afe1cabf8a49909a33c8618d1394056c23fc2ed`。未运行新100M、未打CSV交付包、未使用确认数据拟合或选择阈值；性能收益待root安排交错计时。

## 其他无模型改动的上限

当前没有第二项已证明有高收益的初始化优化。DIRECT初始化日志分项之外仅余约0.089s，其中还含Topology、endpoint class、gated与Context初始化；仅删当前模型不读的full profile初始化也不可能省掉数秒。ring加载只有约0.31s本地固定成本，优先级低于逐行快路。

随机arena访问可保留一个后续假设：当前主循环先发完整256行的prefetch，再消费8行向量批，且有效/空地址都发L1提示。若计数器证实prefetch过早或缓存挤占，可单独试固定64行前瞻的滚动prefetch（不改变表、地址或值），让预取更接近消费；它需要独立宏、标量尾部及全输出等价检查。这里只指出代码上的时间距离，没有证明cache miss占比或收益，不在当前候选中修改，也不广扫参数。
