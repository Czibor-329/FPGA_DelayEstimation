# 均匀随机准确度下限放宽至 98 后的时间实验

本轮目标是均匀随机准确度至少 98，时间分严格高于 98。17 号在 1 亿行上的准确度为 98.11383，本地外推时间分为 97.70948，比原 W 的 96.65391 更快，离 98 尚差 5.2294 CPU 秒／10 亿行。新增的第 84 片独立得到准确度 98.11359。两项均不是平台成绩，也没有覆盖全部 84 片。[17 号 U100M 回执](../build/experiments/time98-v1/compact-vq-fused-17-U100M.json) · [第 84 片原生评分](../build/eval/compact-vq-fused-17-native-shard84-v1/summary.json)

## 为什么 98 分要求少于 36 秒

每个候选通过原生程序读取两列请求、逐行写出预测，随后由独立评分器与三列黄金文件核对。令 $N$ 为实测请求行数，$P$ 为完整估计器进程的 CPU 秒数，$Q$ 为程序记录的查询 CPU 秒数，包含 CSV 读写。仓库按一次进程启动、查询成本随行数线性增长，外推十亿行总 CPU 时间 $T$ 和本地时间分 $S$。

$$
T=P+\left(\frac{10^9}{N}-1\right)Q,\qquad S=100-\frac{T}{18}.
$$

因此 $S>98$ 要求 $T<36$ 秒。以 18 号 U100M 为例，$P=4.338951$ 秒、$Q=4.295381$ 秒，实测查询为 42.954 ns/行。计入 0.043570 秒的一次性开销，每行查询须低于 35.956 ns。评分器在进程计时结束后运行。表中时间分均由本地 CPU 外推。[换算口径](optimization-plan.md) · [原生运行与评分明细](../build/eval/compact-target80-18-native-U100M-v1/summary.json)

## 模型改动与实测结果

W 用纵向表 V、横向表 H 和近区表估计端点间延时。本轮 11 号只保留 V 和几何修正，横向距离超过 39 时按原模型的十列周期折回查表，再用实际距离计算基础延时。17 号把 V 的每条延时曲线编码为一个 16 位字，其中 6 位选取 64 条代表曲线之一，10 位表示偏置。程序在消费归一化结果时直接生成查表地址。这些代表曲线由架构表构造，预测全程保留原始源、目标端口身份。[11 号开发消融](../build/experiments/time98-v1/no-H-v-only98-v1/report.json) · [17 号码本构造](../build/experiments/time98-v1/v-vq64-v1/protocol.json)

18、19 号保留全部 208 个源端口，将 288 个目标端口按可达末级连线归入 80 组，并为实际端口对保留偏置。18 号直接装入已生成的表，远区使用 16 位曲线码，两个坐标方向的归一化距离都不超过 6 时读原始近区表。19 号把远区曲线改为单条直线，近区半径扩大到 12，以补偿直线近似损失的准确度。[18 号分组与资产](../build/experiments/time98-v1/single-end-v39-v1/materialized-layout.json) · [19 号单线模型与开发验证](../build/experiments/time98-v1/single-end-v39-v1/affine-c12/materialized-oracles.json)

| 候选 | 实测行数 | 查询 CPU 秒 | 完整进程 CPU 秒 | 均匀准确度 | 外推十亿行 CPU 秒 | 本地时间分 |
|---|---:|---:|---:|---:|---:|---:|
| [11 · V39](../build/experiments/time98-v1/core-vonly39-11-U10M.json) | 1000 万 | 0.41366 | 2.08100 | 98.14915 | 43.0334 | 97.60926 |
| [11 · V39](../build/experiments/time98-v1/core-vonly39-11-U100M.json) | 1 亿 | 4.18565 | 5.82596 | 98.14964 | 43.4968 | 97.58351 |
| [17 · 64 条代表曲线](../build/experiments/time98-v1/compact-vq-fused-17-U10M.json) | 1000 万 | 0.38812 | 2.08545 | 98.11341 | 40.5092 | 97.74949 |
| [17 · 64 条代表曲线](../build/experiments/time98-v1/compact-vq-fused-17-U100M.json) | 1 亿 | 3.95247 | 5.65712 | 98.11383 | 41.2294 | 97.70948 |
| [18 · 80 组、近区半径 6](../build/experiments/time98-v1/compact-target80-18-U10M.json) | 1000 万 | 0.40669 | 0.45422 | 98.09179 | 40.7164 | 97.73798 |
| [18 · 80 组、近区半径 6](../build/experiments/time98-v1/compact-target80-18-U100M.json) | 1 亿 | 4.29538 | 4.33895 | 98.09361 | 42.9974 | 97.61126 |
| [19 · 80 组单线、近区半径 12](../build/experiments/time98-v1/compact-affine80-19-U10M.json) | 1000 万 | 0.49588 | 0.58161 | 98.03735 | 49.6736 | 97.24035 |

各数字对应一份输入的一次运行。U100M 上，18 号较 11 号的查询多用 0.110 秒，但完整进程少用 1.487 秒，直接装表降低了一次性成本。17 号查询比 18 号快 3.43 ns/行，尽管启动更慢，外推十亿行完整进程仍省 1.77 秒。11 号 U10M 的运行记录注明可能同时存在 CSV 探针，应优先采用它的独占 U100M 回执。另一个保留全部目标端口的单线候选 18b，在 U10M 得到准确度 98.12465、外推时间分 97.59260。[18b 回执](../build/experiments/time98-v1/compact-affine39c12-18b-U10M.json)

把两行交错解析、压紧每行元数据后，20 号（对应 17）和 21 号（对应 18）的 U10M 查询分别为 40.49 和 40.74 ns/行。22 号将 17 种跳步在 66,000 个位置的完整横纵结果预先展开，增加约 9 MB；查询反而升至 50.94 ns/行，准确度与 18 号一致。LLVM BOLT 对 18 号的配对实验也未提速。以上候选均未因局部分项较快而晋级。[20 号](../build/experiments/time98-v1/compact-fastlane-20-U10M.json) · [21 号](../build/experiments/time98-v1/compact-fast80-21-U10M.json) · [22 号](../build/experiments/time98-v1/compact-hop80-22-U10M.json) · [BOLT 配对](../build/experiments/time98-v1/bolt-toolchain-v1/paired-U10M/summary.json)

文件系统也影响对比。同样的 18 号包移到 WSL 原生 ext4 后，U10M 输出的 SHA-256 与仓库挂载盘一致，查询从 0.40669 变为 0.46786 秒。同一 ext4 环境中的原 W 为 0.64114 秒、准确度 99.37285。此组单次结果说明，同盘比较和扩大行数对判断几纳秒的差异都很重要。[ext4 上的配对实验](../build/experiments/time98-v1/ext4-U10M-v1/report.json)

## 留给预测的时间

为测量输入输出和归一化之后的余量，距离诊断复用 18 号冻结的两列解析器、完整端点归一化和写出器。设 $k_x=\lfloor|dx|/10\rfloor$、$k_y=\lfloor|dy|/12\rfloor$，有效非同点请求写出几何修正加 $256+125k_x+c_y k_y$，其中 $dy<0$ 时 $c_y=125$，其余情况取 127。这个公式省去预测表读取，保留实际请求的横纵位移和几何计算。独立重算的 U1M 输出逐字节通过。[诊断程序与构建记录](../build/experiments/time98-v1/normalize-distance-diagnostic-v1/build.json)

U10M 诊断查询为 30.963 ns/行，准确度降至 76.97413。若沿用 18 号 U10M 的一次性开销，在此基础上加回预测的余量只有 **4.99 ns/行**。18 号 U10M 查询比诊断多用 9.71 ns/行，要达到目标，需从这段观测差额中省约 4.72 ns/行，即约 49%。两次历史纯 CSV 对照使用合成四位输出，分别测得 29.36 与 31.11 ns/行。这些跨次观测给出当前路径的时间预算，不能据差值精确拆分归一化的开销。[距离诊断及两组纯传输回执](../build/experiments/time98-v1/normalize-distance-diagnostic-v1/U10M-report.json)

进一步减少局部几何运算也做了原生验证。18 号移除中央区域的绕行延时后，U10M 准确度为 98.06464，查询却升至 49.809 ns/行。若同时取消跨区时的横向位移修正和 292 延时补偿，开发集前 75 万行就降至 97.64575，因此该配置止于开发筛选。[几何消融](../build/experiments/time98-v1/target80-geometry-v1/report.json) · [移除绕行项的原生回执](../build/experiments/time98-v1/target80-geometry-v1/native-U10M-screen.json)

## 方法依据和数据覆盖

23 号将 80 个目标组与 80 个不宜共享的原始目标打包，启动时将截距修正吸收进 288 目标的完整表，查询时不再读取组映射、偏置或近区表。实际 ZIP 为 98,395,904 字节。U10M 准确度 98.05793，查询 42.432 ns/行，初始化 0.190 秒，时间分 97.63185。选择目标例外只使用架构表；生成的 113,577,984 项与独立展开器逐项核对。[架构选择与复算](../build/experiments/time98-v1/expanded-v39-v1/report.json) · [23 号完整程序](../build/experiments/time98-v1/compact-expanded-23-U10M.json)

均匀生成器只选无需外部跳步的源和目标。24 号仅在一组 8 个请求全部符合条件时省去跳步，25 号进一步预先计算横坐标对的精确几何量。开发 U1M 所有完整向量均可命中；公开 1M 只有 17/124,998 个完整向量命中。相同 U10M 请求上，24 号和 25 号的准确度、完整输出 SHA 均与 23 号相同，查询分别为 40.494 和 40.975 ns/行。[适用范围实测](../build/experiments/time98-v1/hop-free-coverage-v1/report.json) · [几何对照](../build/experiments/time98-v1/nohop-guard-v1/safe-summary.json) · [24 号](../build/experiments/time98-v1/compact-nohop-24-U10M.json) · [25 号](../build/experiments/time98-v1/compact-nohop-pair-25-U10M.json)

Petelin 与 Betz 按线型、方向和相对位移组织 FPGA 路由代价表，为保留源端口、让部分目标共享表项提供了研究依据。80 组的划分、端口对偏置和近区半径均取自本仓的架构与开发实验。17 号借鉴 Linde、Buzo、Gray 的向量量化方法，用有限个代表向量表示原曲线。论文给出建模方法，各候选的误差和 CPU 成本由上述本地实验决定。[Petelin–Betz，FPL 2016，§IV-D](https://www.eecg.utoronto.ca/~vaughn/papers/fpl2016_complex_routing.pdf) · [Linde–Buzo–Gray，1980](https://www.cs.cmu.edu/~bhiksha/courses/mlsp.fall2010/class14/LBG.pdf)

U1M 取自已用于开发的第 01 片。码本与分组选型通常在前 75 万行筛选，后 25 万行检查同一开发样本内的稳定性。U10M 为完整第 01 片，U100M 为第 01–10 片顺序拼接，两种规模互有重叠。表内准确度只覆盖各自行数的均匀随机请求；坐标集和机制集属于另外的验证范围。[U100M 原片与 SHA-256 清单](../build/samples/uniform-screen100m.concat.json) · [开发样本与选择记录](../build/experiments/time98-v1/single-end-v39-v1/report.json)

84 片指第 01–50 片的原有 5 亿行，加上第 51–84 片按每片 1000 万行计划的新增 3.4 亿行。仓内有 84 个连续命名的源文件及其文件状态记录。早先的 H18 包已在第 01–50 片完整运行，U500M 准确度为 99.09932；扩展监督程序在重新核对旧片时停止，新增 34 片评分为 0 行。当前没有 11、17、18 或 19 号在 8.4 亿行上的统一准确度回执，也没有这一规模的单进程时间记录。[原 50 片内容清单](../build/samples/U500M.concat.json) · [H18 的 U500M 回执](../build/experiments/time98-v1/core-h18-09-U500M.json) · [84 片文件记录](../build/experiments/h18-uniform840-v1/plan.json) · [扩展停止记录](../build/experiments/h18-uniform840-v1/cancellation.json)
