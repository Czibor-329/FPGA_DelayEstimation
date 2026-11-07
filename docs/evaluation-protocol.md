# 本地评测与独立审计口径

审计日期：2026-11-04。所有命令、输入、输出及资产限于 `D:\project\RD_EDA_minimal`；Linux 对应 `/mnt/d/project/RD_EDA_minimal`。本文记录可以复现的本地证据，不代替平台结果。

## 指标与约束

- 准确度为 `100 × mean(1 - tanh(4 × abs(prediction - golden) / golden))`，并非精确命中率。目标是严格 `>99.3`。本地 scorer 对 `golden=0` 约定预测为0得满分，否则0分；该特殊约定需要与平台保持一致。
- 文档记载的时间公式为 `100 × (1 - avg_cpu_ms / 1,800,000)`，超过30分钟为0；5次平均CPU时间72秒恰好对应96分。时间覆盖启动、解码、预处理、输入输出和查询。1小时超时、任一次超内存均使作品无效。
- `docs/赛题描述.md` 明确说明线性时间公式由平台截图反推；本精简仓库未包含原截图，因此这项审计没有把反推公式升级为已核实的官方明文规定。
- 本地筛选保守使用 ZIP `<=104,857,600` 字节、峰值RSS `<=2,000,000,000` 字节、单线程。2GiB虚拟地址预留不等于2GB RSS；不能用地址空间限制替代RSS统计。
- 一致性需同一固定输入运行5次，结果逐字节一致。单次SHA仅证明结果身份，不能证明5次一致。

## 新评测器

`tools/evaluate.py` 要求 Linux/WSL，默认使用 `runtime/estimate`、`runtime/assets` 和 `build/bin/score`。输出目录必须不存在。它在启动前记录输入、程序、资产树、scorer、评测器自身的SHA256以及主机、CPU、内核、亲和性、命令；运行结束后重新核对输入与运行资产身份。

默认调用仍显式传入 `--graph/--model`。可选 `--native-invocation` 只给程序传入 `-in INPUT -out OUTPUT`；指定的 `--assets` 必须严格等于已解析程序路径旁的 `assets` 目录，并存在。原生模式继续核对资产、包、输入和输出身份及全部资源/评分条件；`taskset` 只作为外层亲和性包装器。最终包应解压到独立目录，再以此模式验证平台式调用能自行定位资产。

基准程序通过 `wait4` 记录整个子进程的 user+system CPU时间。监控周期默认10ms，采样 `/proc/PID/status` 的 Threads、VmHWM 及直接子进程；发现多线程、子进程、超RSS或超墙钟期限即停止。结束时再以 `wait4.ru_maxrss` 核对全生命周期峰值RSS，捕获采样间隔内的内存峰值。线程及子进程采样不能证明两个采样点间从未出现瞬时活动；提交代码还需静态检查。监控有少量调度开销，本地速度不等于平台速度。

先让 estimator 完整写出CSV并退出，再执行scorer（或满足下述严格身份条件时复用既有评分）。输入/输出hash、scorer和评分时间均不计入 estimator 的CPU/wall。输入预先hash会温热文件缓存，因此这些结果不能声称为冷缓存测试。带golden的三列本地输入与平台两列请求文件的I/O字节数也不同；评估真实请求格式时使用下述独立request/golden模式。

scorer验证严格 `From,To,delay` 表头、恰好三列、非负整数延时、完整输出行数及每行两个请求字段和顺序，拒绝缺行、余行及格式错误。它输出平均准确度、原始 `score_sum`、MAE、精确数、低估/高估数、偏差方向、相对误差桶及gold延时桶。它不支持直接评分带路径的 `delay_estimate_check.csv` 格式，也不证明输入查询互不重复。

单个输入命令（PowerShell外层应使用 `login:false`）：

```powershell
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/project.py build-scorer
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/evaluate.py --input build/samples/uniform01_1m.csv --binary runtime/estimate --out-dir build/eval/frozen-u01-1m --timeout 180 --cpu 2
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/evaluate.py --input build/samples/uniform01_1m.csv --binary build/baseline/estimate-rebuilt --out-dir build/eval/rebuilt-u01-1m --timeout 180 --cpu 2
```

选择尚未使用的输出目录；上述目录若已有证据，必须换名称。`--cpu` 应为当前允许使用的逻辑CPU。`--repeats 5` 执行5次并逐输入比较输出SHA；`--accuracy-min 99.3` 要求加权准确度严格大于99.3。旧 `tools/project.py run` 仍采用3GB/180秒诊断守卫，不能代替本工具的2GB检查。

默认 `--retain-outputs all` 保留所有CSV。最终大输入5次一致性可使用 `--retain-outputs first`：每输入保留第一次成功输出；后续每次仍完整落盘、评分、计算SHA并与首份比较，先保存完整run.json和summary证据，再删除该次相同的CSV。被删除输出标记 `output_retained=false`，原路径、SHA、字节数、score和日志均保留。删除发生在estimator退出及计时结束后，不能省掉真实输出I/O。SHA不一致或评分失败的输出不会删除，并使本次评测失败。删除只接受本次新建目录内的预期输出文件，核对评分后文件身份，拒绝符号链接、硬链接和输入/golden/程序/资产路径；已有证据目录始终不能复用。

可选 `--reuse-identical-score` 默认关闭，仅节省离线验证器重复读取gold/输出的开销。第一次必须完整执行严格scorer并成功；后续同一输入仍完整运行estimator和全文件输出SHA，仅当输入及gold的路径/内容SHA/文件状态、scorer内容SHA、输出字节数与SHA全部相同时复用首份score。记录 `score_reused_from`、首次完整评分记录文件的SHA及全部身份依据，并明确 `scoring.executed=false`。每次检查输入/gold的文件状态，发生变化即重新hash且不复用旧身份；最终验收仍重新完整hash全部输入/gold和运行资产。不同输出必须完整评分并因一致性失败而保留。此功能兼容 `--retain-outputs first`，不改变任何estimator启动、查询、输出或CPU/wall测量，也不是提交估计器的查询缓存。最终5次可合用 `--repeats 5 --retain-outputs first --reuse-identical-score`。

两列request与三列golden分离：

```powershell
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/strip_labels.py --golden build/samples/uniform-screen100m.csv --output build/samples/uniform-screen100m.request.csv --rows 100000000 --sha256 20377950745e955b46175387aece80f71afe7c10ac54ab8333856b72106e6d48
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/evaluate.py --input build/samples/uniform-screen100m.request.csv --golden build/samples/uniform-screen100m.csv --binary runtime/estimate --package dist/ring-corner12stream.zip --out-dir build/eval/frozen-screen100m-request --timeout 180 --cpu 2 --accuracy-min 99.3
```

`strip_labels.py` 自动编译 `strip_labels.cpp`，使用4MiB输入和4MiB输出缓冲逐行转换，不载入整份数据；记录源/输出SHA、源前后不变、行数、字节数和构建身份。只移除最后的整数标签列，保留所有请求字段、重复请求及顺序，并把CRLF规范化为LF。它先写新 `.partial` 文件，完整验证后发布request及 `.csv.json`；已有输出或失败残留均拒绝覆盖。**去标签不是新数据集或独立验证集。** `evaluate --golden` 要求恰好一个两列 `--input`，分别记录request/golden身份，再用scorer验证输出与golden的请求字段及顺序。

分片清单可采用以下JSON，路径相对于清单文件；`rows`、`sha256` 为可选且推荐的预期身份：

```json
{"shards":[
  {"path":"../../data/uniform_1b/data_01.csv","rows":10000000},
  {"path":"../../data/uniform_1b/data_02.csv","rows":10000000}
]}
```

每个分片还可选填 `"golden":"相对清单的gold.csv路径"` 和 `"golden_sha256":"..."`，此时该片 `path` 必须为两列request；不填则 `path` 本身为三列golden。

将清单放在 `build/manifests/example.json`，使用：

```powershell
wsl -d Ubuntu --cd /mnt/d/project/RD_EDA_minimal --exec python3 tools/evaluate.py --manifest build/manifests/example.json --binary runtime/estimate --out-dir build/eval/example-shards --timeout 180 --cpu 2
```

每片产生独立CSV、日志和run.json，summary.json按行数加权，不能平均各片百分比。`aggregate.rows` 包含所有重复执行的行数；`input_rows_per_repeat` 仅是每轮输入行数，**不是去重后的请求数量**。分片每次重新启动，`restart_cpu_s_sum` 包含多次初始化；既不能把其总和当1B单次时间，也不能仅扣除初始化后宣称平台时间。完整1B单次计时必须将1B请求作为一次程序调用输入；无需为了准确度汇总强制合并文件。

可加 `--package dist/candidate.zip`。工具核验ZIP大小、无重复条目、所有条目正好对应选定程序/资产的SHA256及程序执行位。最终准确度、RSS、耗时、5次一致性和平台证据必须指向同一个固定ZIP SHA；仅生成包不等于通过验收。

## 数据身份与泄露边界

- `coordinate_1b` 是1000源坐标、25000坐标对、每对200×200端口的分层设计，不是10亿独立坐标对或全空间简单均匀样本。按源坐标/坐标对分组；不可把同一端口矩形的行随机分到训练与验证。
- `mechanism_100m` 是500个机制family、4000坐标对；每family含8姐妹、100×250端口。原生TRAIN/CAL/DEV按有向 `(dx,dy)` 形状固定划分，同形状的5种机制及所有姐妹必须共享split。该数据主动选取近中远机制对照，不代表均匀总体。元数据明确 `split_not_fully_independent_blind_test=true`。
- 两者均声明 `cross_dataset_exclusion=false`。跨数据集不能默认无重复，换文件名/seed本身不能证明排除训练样本。
- 当前 `uniform_1b` 只有30片、3亿行；没有原始state/summary/seed/采样身份。库存明确 `frozen_test=false`，只能按本次实验预注册用途使用，不能伪造恢复状态或宣称完整1B验收。
- 仓内 uniform v7 生成器在60200有效SRB、208源端口、288目标端口、不同SRB有向对上均匀提议，做可达性及完整key去重；它排除同SRB和raw Net别名，且不排除旧数据集。该分布不等于已证明的官方隐藏分布，代码存在也不能补足旧0.3B生成身份。
- 数据分工遵循 `docs/optimization-plan.md`：01..05开发、06..10筛选、11..30确认、后补0.7B最终验收。确认集若被用于修改参数或挑选模型，即成为开发证据；需记录首次暴露和冻结候选。旧快照缺历史身份，也不能保证在本次实验之前从未参与开发。
- `tests/fixtures/fast-tails.csv` 缺少gold来源证明，且其首行标签与公开同请求不同；只能用于格式/版本回归，不能据此证明生成器gold有误，也不能作为独立准确度gold。

残差校准若使用已整体诊断的uniform01前1M，其hash拆分后的30%应称“开发留出”。固定坐标pair分组避免同pair跨split；记录hash算法/种子、候选key、整数残差枚举范围、稀疏回退阈值。拟合目标应直接最小化官方tanh损失，使用最终部署顺序和 `max(0, base + delta)` 的整数输出，gold=0规则保持一致。不要再给tanh损失重复叠加相对误差权重。按总样本量计算各组损失贡献；不能仅挑高误差小组宣布总体提升。诊断矩阵必须与程序CSV逐行核验后再关联gold。

## 已核实的包与复现边界

2026-11-04原始 `dist/ring-corner12stream.zip` 为99,188,542字节，100 MiB上限下余量5,669,058字节；包含23项、解压payload共701,483,941字节。全部条目已与 `runtime/` 对应文件逐项SHA比较一致。

- ZIP SHA256：`d3eb8cbc2e922d7e114227a7bdf5a50789294d830e3316b40954b51222de9fba`
- `runtime/estimate` SHA256：`81357cef38ea07587ed2f14d70b899fc72a06241d23695fd45cd1259188f8ebe`
- 原程序为静态x86-64 ELF、需要AVX2；程序按自身路径寻找相邻assets，支持标准 `estimate -in ... -out ...` 调用。
- `tools/project.py build` 在本机GCC15.2、静态liblzma下可重建源码，记录依赖SHA和编译器；它明确 `pgo=false`，没有提供原程序构建参数/PGO资料。可重编译不等于二进制字节或性能复现，需同输入输出一致性及独立速度对比。
- `tools/package.py` 原样保留资产压缩记录，只替换 `bin/estimate`，验CRC和全部解压字节。它仅报告超100 MiB，不主动拒绝；因此晋升时必须读取 `zip_limit_pass`，或使用新评测器的 `--package` 硬性检查。
- 对当前 `src/` 的静态搜索未发现线程创建、子进程启动、Dijkstra/A*或priority_queue搜索入口；已见缓存为架构/源site元数据。此结果与运行时采样共同构成合规证据，不把文件名中的“exact”或“cache”误判为实际路径搜索或完整请求答案缓存。

## 工具验证

`build/evaluation-audit-selftest/` 记录小型模拟验证：tanh公式及误差方向与手算一致；7种CSV格式/数量/顺序错误均被拒绝；重复执行的一致性及加权统计正确；64MB模拟分配在32MB测试上限下被终止，双线程及超时模拟器均按预期失败并保存证据。这些工具自测不消耗平台机会，也不是候选大规模准确度/速度测试。

两列模式另验证了流式转换后所有请求字段/顺序不变，以及单输入 `--golden` 与manifest `golden` 两种接口，均通过逐行评分和前后身份检查。

输出保留模式的小型模拟证据在 `build/evaluation-audit-selftest/retention-mztucaas/selftest.json`：默认all保留；first对两个输入各执行5次后仅保留各自首份，同时完整保留40行评分和5次一致性证据；不同SHA的重复保留并判失败。符号链接、硬链接、评分后变化、资产目录及输出目录外路径的拒删检查均通过。

评分复用的小型模拟证据在 `build/evaluation-audit-selftest/score-reuse-olzo7d1r/selftest.json`：默认关闭时每次完整评分；开启时5次相同输出只执行一次scorer，与保留首份模式兼容。相同输出但gold被修改时重新hash、重新完整评分且最终身份失败；不同输出完整评分、保留并判失败。输入/gold/scorer/output任一SHA变化、此前评分失败或仅来自复用的记录，均不能作为复用依据。

原生调用的小型模拟证据在 `build/evaluation-audit-selftest/native-kc_h_iab/selftest.json`：默认参数不变、native仅有-in/-out、非相邻assets被拒绝。备用包 `dist/candidates/ring-pgo-control-20261104.zip`（99,188,529字节，SHA `26f25261c573c6cdcf07c6c808fb4abbcbd623c52ac28e020c16184053ee7d9b`）安全解包到 `build/release-smoke/pgo-control`，ZIP路径/CRC/执行位验证通过，原包未改。ZIP程序权限为0755；两份seed-chunks资产继承原包0600，其余资产0644。Windows挂载盘实际呈现0777，记录未声称Unix权限逐位复现。

该解包程序以原生调用、CPU6、两列uniform01_1m.request.csv及对应gold完成一次smoke，准确度99.36400381882312、RSS1,821,466,624字节、采样线程1，所有包/资产/输入身份保持。输出SHA `ef20296954364a6d4589ab289626b16f3c88b183ed3a41d17d249036fbcfc184` 与现有frozen同1M逐字节一致。完整证据为 `build/eval/pgo-control-native-u01-1m/summary.json` 和 `build/release-smoke/pgo-control/native-smoke.json`。这是本地正确性及资源smoke，不是速度比较、平台结果或五次一致性验收。

## 本阶段审计结果

以下是准确度/正确性参考，全部运行资源及格式检查通过，并绑定各自ZIP的程序及独立资产。reference包安全解压前已检查路径不越界、无绝对路径/盘符/重复项/符号链接；解压时验证CRC，原ZIP保留。

| 程序/数据 | 行数 | 准确度分 | 峰值RSS字节 | 采样线程 |
| --- | ---: | ---: | ---: | ---: |
| frozen ring / uniform01前1M | 1,000,000 | 99.3640038188 | 约1,821,470,720 | 1 |
| accuracy.zip / 同一uniform01前1M | 1,000,000 | 99.2605487316 | 1,925,390,336 | 1 |
| q2.zip / 同一uniform01前1M | 1,000,000 | 99.2487295125 | 1,925,386,240 | 1 |
| frozen ring / uniform01..05开发集 | 50,000,000 | 99.3627284553 | 1,821,470,720 | 1 |
| frozen ring / 旧公开集 | 1,000,000 | 99.2936145606 | 1,821,470,720 | 1 |
| frozen ring / 派生same-pin零标签 | 31,744 | 100 | 1,821,466,624 | 1 |

same-pin原文件是两列无gold；先逐行确认两个pin字符串完全相同，再按同一节点零长度路径构造 `build/samples/same-pin-golden.csv`。这是明确来源的正确性fixture，不是官方隐藏gold。

旧accuracy/q2方案在该同集比较中分别比当前ring低约0.103455/0.115274分；没有证据表明当前ring压缩/速度方案导致准确度下降。旧public与uniform分布不同，且当前public分数低于uniform；不得表述为“相对public准确度下降”。两旧方案在这份1M上均未达99.3，`passed_local_checks` 只表示本次未设置准确度门槛时的格式/资源/身份检查通过。

证据位于 `build/eval/reference-accuracy-u01-1m/`、`reference-q2-u01-1m/`、`frozen-uniform-dev50m/`、`frozen-public-reference/`、`frozen-same-pin-reference/`。所有这些结果都不足以证明新随机1B最终验收、平台时间96分或5次一致性已完成。

## 无损forest LUT只读审计

当前4树原模型共32个split，涉及13特征。LUT通过9维阈值分区合并成72,576个整数值，未读取gold拟合参数，不属于完整请求答案缓存或路径搜索。

- `kx>4/6/7` 等价于 `abs(dx)>=50/70/80`，`ky>3/6/8` 等价于 `abs(dy)>=48/84/108`；`dx>-70` 必须与 `dx<=-70` 区分，边界-70已覆盖。
- x、y、min/max位置、slope、median、eligible、q1、lift、margin分区覆盖全部原split。位置6态使用真实 `min_x<=max_x` 不变量。
- 表生成先累加所有Q4096叶，再一次按绝对值加2048、右移12位并恢复符号，等价于原 `scalar_q` 加 `round_q4096`，没有逐树提前取整。
- AVX2按字节偏移读取32位，最后index=72,575需要访问到72,578；表的额外3字节恰好覆盖。左移24再算术右移24正确扩展负int8，值域为[-8,39]。
- SIMD最终仍以 `valid && !zero` 控制应用残差，否则保留原old值；不足8行的tail继续使用原标量forest路径。原特征准备对inactive几何特征做掩码，LUT没有扩大invalid/zero索引域。
- 运行头有完整模型fingerprint编译期核对；建议随后补充 `LEAF_SHIFT==12`、`LEAF_HALF==2048` 的断言，避免未来量化常量改变但仍误用冻结表。

已只读审查runtime负责人的C++测试：72,576分区全表与原scalar forest逐一比较，另有65,536真实整数/边界随机探针，含-70和负int8；实际执行结果由root与runtime负责人记录。此审计没有把生成器自比对当成独立测试，也未重复改动已冻结的runtime/test源码。
