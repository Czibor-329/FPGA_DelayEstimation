# 本机提交包评测

源码位于 `src/testbench/`。从项目根目录启动 `src/testbench/启动测试台.cmd`；运行数据仍保存在根目录 `testbench/inputs/` 和 `testbench/runs/`，历史回执原位保留。

## 公开集重复扩充及前缀准确度

`PUBLIC-REPEAT-1B-20261107` 将原公开集的两列百万行请求按原顺序复制 1000 次，只保留一个表头。估计器完整处理并输出十亿行；全部输出仍逐行核验查询字段、行序和整数格式。准确度仅从同一次完整输出中截取前百万行，与原公开金标评分，不用另一次小输入运行代替。

该清单的 `score_prefix` 固定评分行数和 `gold-prefix.csv` 的 SHA-256；回执以 `accuracy_rows` 标记范围，`prefix_conditional_total` 仅为前缀准确度与全量时间组合的参考值。空间不足时对这个新建的请求文件使用 NTFS 透明压缩，逻辑内容与完整读写量不变，实际存储记入清单和回执；其 I/O 时间不能当作与未压缩随机输入严格等价的对照。重复公开请求也不代表互不重复的隐藏数据分布。

时间分为 `max(0,100-CPU/18)`，对应总分的时间项贡献为其 15%。

## 无答案的新随机 1B 计时

`U1B-FRESH-20261106` 为新种子生成的十亿行 `From,To` 请求，使用共享采样器的 `UniformAll`：对现存 SRB 与所有合法源、目标端口均匀提议，拒绝边界处非法 Net 映射，精确去重。包含合法 Net 别名及同一 SRB 查询，不限制为规范化的 208×288 端口组合；不求解延迟，也不进行路径可达性筛选。种子、行数、文件身份和 SHA-256 保存在对应 `inputs/` 目录。

这里的源/目标角色根据可出发或到达的 Arc/Net 判断，不能覆盖某些仅能作为零长度自达查询出现的角色（例如作为源的 ZLE）。全部 496 个端口的同端点情况由 `NET-REPAIR-ALL-DIRECT-20261106` 独立回归覆盖。新 U 是压力计时集，不是全部赛题输入的覆盖证明。

此数据集自动使用无答案计时模式：沿用 workspace 普通文件、单进程固定 CPU 2 的估计器调用，完整写出预测 CSV。进程计时结束后逐行核对 From/To 字段和请求顺序，检查 delay 是非负 int32、完整末行、表头及总行数，同时计算完整输出 SHA-256；不评分、不计算综合分。临时预测文件随运行目录清理，并在回执记录 `output_deleted`。数据生成和输出校验不计入估计器 `cpu`、`wall`。空格、制表符和 CRLF 只在字段边缘规范化比较，不改变请求行序。

测试台启动时也会识别 `inputs/<数据集>/manifest.json` 中 `unlabeled=true` 的已准备数据集，复用其中的 `rows`、文件身份和 `sha256`。`U100M-FRESH` 为新数据的前一亿行，`NET-EDGE` 为不含答案的端点/解析边界回归输入。它们的计时与输出哈希同样保存至 `runs/<id>/`；与原版比较哈希用于验证优化前后结果一致，不将原版预测当作准确度金标。

赛题审计的小型独立金标用例可在同目录放置 `gold.csv`，并在 manifest 中设置 `audit_gold=true`、`gold=[字节数,mtime_ns]`。服务启动时登记，仍通过同一个 `/api/jobs` 跑完整提交包与逐行评分。`AUDIT-20261106-*` 的来源、适用范围和发现的问题见[提交包要求审计](../../docs/submission-requirements-audit-20261106.txt)。这些专门构造的诊断输入不代表隐藏集分布。

```powershell
$best = Get-Content .\dist\current-best.json -Raw | ConvertFrom-Json
$package = 'dist/platform-trial/' + [System.IO.Path]::GetFileName($best.package.path)
$body = @{kind='test'; dataset='U1B-FRESH-20261106'; package=$package} | ConvertTo-Json
Invoke-RestMethod http://127.0.0.1:8765/api/jobs -Method Post -ContentType application/json -Body $body
```

双击 `启动测试台.cmd`，选择提交包和数据集后开始测试。也可在服务启动后用 PowerShell 提交同一个任务。

```powershell
Invoke-RestMethod http://127.0.0.1:8765/api/jobs -Method Post -ContentType application/json -Body '{"kind":"test","dataset":"U1B","package":"dist/platform-trial/TES-L2-FILE.zip"}'
```

默认工作目录模式在 D 盘保留两列请求和黄金 CSV。估计器以单进程、固定 CPU 2、普通文件 `-in` 和 `-out` 运行。在支持的 WSL 上，测试进程为同一对文件使用较大传输块的临时挂载。每次任务的实际挂载、CPU 型号、亲和性和内核记录在 `runs/<id>/status.json` 的 `environment` 中。对比提交包时使用同一环境下的回执。

支持 Windows 原生文件访问时，提交包由 `py.exe -3` 调用 `package_io.py` 在 Windows 端提取到本轮临时目录。测试台原有的空间、路径和符号链接检查保留；提取器在写入前检查全部成员，额外拒绝盘符、反斜杠穿越和 NTFS 流等跨平台非法路径。`zipfile` 完整读取每个成员并验证 CRC，提取过程不运行提交包。回执的 `package_io` 为 `windows-native` 或 `linux`，`harness_sha256` 包含 `package_io.py` 的实际版本。

平台不支持原生文件访问，或原生辅助进程无法启动时，使用 Linux `zipfile` 提取。原生辅助进程已启动后若返回错误（包括非法路径、CRC 错误或写入失败），该轮直接失败，不回退重试。两种后端均执行提取器的路径检查和 CRC 校验，估计器的运行方式和计时范围保持原有定义。一次 TES-NEAR0 直接提取对比由 Linux 的 9.685 秒降至 Windows 原生的 6.398 秒，两份结果的 23 个文件均逐项 SHA-256 匹配原 ZIP；近期实际任务解包约 6.4 秒。这些是本机解包观测值，不代表估计器加速或综合分收益。

提取器带有合法文件、非法路径、符号链接、CRC 损坏、启动失败回退及原生拒绝不回退的小测试，可在项目根目录分别检查 Windows 和 Linux 后端：

```powershell
py -3 src/testbench/package_io.py --self-test
wsl --exec python3 /mnt/d/project/RD_EDA_minimal/src/testbench/package_io.py --self-test
```

首次准备输入会核对行数并记录请求的 SHA-256。快速验证模式首次读完请求文件后，将哈希、卷标识、文件 ID、NTFS 变更编号及该轮任务 ID 保存到 `inputs/<数据集>/request-verification.json`。以后各项身份均吻合时可复用该哈希。出现写入、替换、日志标识变化或无法取得变更编号时，重新计算全文件哈希。从验证开始至任务结束，Windows 以禁止写入及替换的方式保持该请求文件打开。

估计器退出后，Windows 原生评分器读取完整黄金和预测 CSV，逐行比较两列查询字段与行序，并在同一次读取中计算预测文件 SHA-256。评分器可并行解析和计算每行的分值，按原行序累计综合与分桶统计。累计在工作线程中有序执行，与主线程的读取和哈希重叠；最多同时保留四块，解析、读取或累计失败会唤醒所有等待线程并退出。测试进程在成功或捕获异常时清理本轮临时预测文件。Windows 评分器使用 PATH 中可用的 MinGW C++ 编译器构建。缺少该编译器时，测试台使用 Linux 评分器与单独的完整预测哈希。

回执的 `cpu` 是计入条件综合分的估计器完整进程 CPU 秒，`wall` 是该进程的实际经过秒，`total_seconds` 覆盖整次任务。`phase_seconds` 显示解包、校验、估计器和评分的实际经过时间。`input_hashed_in` 指向最近一次对同一请求计算 SHA-256 的任务。`score.json` 保留每项评分统计。

估计器由 `estimator_process.py` 使用 `wait4` 单独回收，`cpu` 为该进程完整的 user+system 时间，`process_peak_rss_bytes` 为内核记录的生命周期峰值。运行期间约每 20ms 检查 RSS、线程数、子进程及 CPU/墙钟时限；超过保守 2,000,000,000 字节 RSS、单线程限制或一小时时限会终止并判定失败，退出后再核对内核峰值。`resource_limits_passed` 记录结果；短于采样间隔的线程活动仍需结合源码检查，不能以一次采样证明所有瞬时行为。

时间分按仓库既有线性公式计算，到 1800 秒后保持为 0，不继续扣成负分；一小时超限由资源检查判失败。30 分钟以内的条件综合分仍为 `0.8*A + 20 - CPU/120`。时间公式原始截图缺失，报告继续将此分数标作本地条件综合分。

同一固定 ZIP、请求和黄金数据的五次完整测试才构成本地五轮验收。每轮均完整写出 CSV，核对完整 SHA-256；可以使用下述 `repeat_of` 安全复用一致输出的评分。择优报告需区分候选筛选单轮分数与最终五轮平均 CPU，也不能将本地五轮称为平台验证。

可在测试请求中显式加入 `"gold_mode":"compact"`，或用 `{"kind":"prepare","dataset":"U1B","gold_mode":"compact"}` 单独准备。首次从完整黄金文件生成分块标签，记录黄金原文、两列规范请求和缓存字节的 SHA-256，并独立重读缓存核对哈希。每块保留 262,144 行以内的原始查询字段摘要与逐行 16 位或 32 位标签。以后各轮逐行解析预测、按顺序重算每块查询字段 SHA-256，与该块对应标签计算原有全部统计，并计算整份预测的 SHA-256。缓存写在 `inputs/<数据集>/gold-labels-v1.*`。缓存损坏、文件身份变化或格式不可用时会重建或使用完整黄金 CSV。默认 `full` 使用完整 CSV。

重复计时时，可在测试请求中加入 `"repeat_of":"首轮任务ID"`。每轮都完整执行估计器并记录新的 CPU 和墙钟时间。复测器同时核对提交包、请求、黄金文件身份、评分程序、首轮评分文件和本轮完整预测的字节数、SHA-256。匹配时回执写入 `scoring_executed=false`、`score_reused_from` 和黄金文件的完整 SHA-256；任意检查不满足则重新逐行评分。缺少所需凭据的历史回执仍可查看，新版测试台生成的首轮回执可用作复测依据。

在项目根目录可用以下命令检查评分快速路径与标准评分器的一致性，以及输入修改后的重新验证。

```powershell
wsl --exec python3 -m unittest discover -s src/testbench -p test_fast_verification.py
```

## 快速全量核验

页面的“快速全量核验”对应以下请求。估计器仍以 `-in`、`-out` 两个普通文件运行，完整写出每一行。此模式使用临时 Btrfs 压缩卷，其稀疏镜像保存在本轮目录，由本机 Windows 文件服务读写。任务完成后卸载并删除镜像。

```powershell
Invoke-RestMethod http://127.0.0.1:8765/api/jobs -Method Post -ContentType application/json -Body '{"kind":"test","dataset":"U1B","package":"dist/platform-trial/TES-NEAR0.zip","storage":"workspace-compressed","gold_mode":"compact"}'
```

首次准备 U1B 精简金标约占 2 GB，保存于 `inputs/U1B/`。每一行的黄金延迟均保留，每个固定行块保存按原顺序拼接查询字段的 SHA-256。每次核验逐行计算误差和原评分统计，验证全部查询块的 SHA-256，并计算完整预测文件 SHA-256。读取、并行校验和按原行序累计统计可以重叠。

“综合分计时”使用标准 NTFS 普通文件路径生成 `conditional_total`。“快速全量核验”记录自身的 CPU 与整轮耗时，便于准确度和一致性开发。压缩卷的系统 CPU 成本反映在该模式记录中。回执中的 `harness_sha256` 与 `scorer_sha256` 保存实际测试台和评分程序的版本。

当前 WSL 需具备 Btrfs、NBD 内核模块与 `mkfs.btrfs`。测试台先查找系统 `mkfs.btrfs`，再查找 `testbench/bin/mkfs.btrfs`。本机已提供后者。临时挂载位于 worker 私有挂载空间，块服务只连接本机回环端口，父任务结束会关闭原生文件服务。
