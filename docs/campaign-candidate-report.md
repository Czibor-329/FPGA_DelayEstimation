# 同包 U500M / M100M / C1B 汇总

`tools/report_campaign_candidate.py` 是新增独立只读报告器。它不修改或调用冻结的evaluate/scorer/summarizer，不运行估计器，不重算大CSV的SHA。旧 `release_acceptance.py` 保留。报告器读取完成的证据、哈希选定ZIP及小型源码/profile档案，并通过同ZIP身份绑定已经执行过的完整payload验证。

默认绑定Q64+CSV PGO包及根的正式路径：

```text
dist/candidates/ring-q64-pgo-20261104.zip
build/eval/q64-native-U500M-single/summary.json
build/eval/q64-native-mechanism-full100m/summary.json
build/eval/q64-native-coordinate-full1b/summary.json
build/eval/q64-pgo-native-u1m/summary.json
build/eval/q64-pgo-native-development/{summary,validation}.json
build/pgo/endpoint-q64-csv-01/manifest.json
build/release-provenance/q64-pgo/provenance.json
```

所有路径可通过同名CLI选项覆盖；`--help`列出完整参数。使用Linux/WSL或Windows Python都只访问精简仓库，内部兼容两种记录路径。

全量结束后：

```sh
python3 tools/report_campaign_candidate.py --out-dir build/release/q64-campaign-final-v1
```

尚未齐全时必须显式draft，并使用新的输出目录：

```sh
python3 tools/report_campaign_candidate.py --draft --out-dir build/release/q64-campaign-draft-v2
```

每次输出 `report.json` 和简洁 `README.md`，拒绝覆盖已有目录。用户最新要求本地只测一次，默认及允许的 `--required-u-repeats` 均为1。每个候选、每份数据采用首轮有效结果，不为取均值或证明重复一致性重跑；一致性标为未评估。M100M和C1B分别列出完整总体，不将三个不同分布混成一个平均准确度。

Q64旧五次任务已按用户指令中止，原始summary及日志保留 `KeyboardInterrupt` 状态。`tools/finalize_single_run.py` 单独完成首轮的输入、gold、output、binary、assets、scorer和ZIP身份核验，不运行估计器或评分器；派生summary明确绑定原summary与首轮记录，只使用第1轮36.661581秒，不选择更快的后续历史轮次。报告器检查这条来源链；原五次任务不被改写成完成。

## 必须通过的身份和门槛

- 同一ZIP SHA/bytes及结构、可执行位、安全解包/CRC记录；ZIP≤104,857,600 bytes。
- 所有完整数据/native样本summary中的binary与22资产身份相同，并有该ZIP直接payload核验；原生调用严格只含 `-in/-out`，assets邻接binary。
- PGO manifest、所有源码依赖与归档commit逐项匹配；profile及源码/build档案实际SHA匹配。当前Q64 commit是d6c1041，不冒充当前HEAD，也不冒充已执行字节相同重建。
- 三份全量输入分别对应指定有序concat。M/C源分片SHA与原生成metadata一致；两列request必须绑定原gold的label-stripping记录。U500M必须使用两列request。
- 每次估计器成功退出、完整严格评分、行数匹配、输入/资产最终未变，RSS≤2,000,000,000 bytes，sampled threads恰为1，无子进程。
- U500M准确度**严格>99.3**。等于99.3不通过。平台时间分≥96没有本地替代判定。
- M/C reference必须绑定已保存frozen baseline的输出及同一gold；绝对误差改善/伤害/相同、官方score变化、原exact伤害、新高估、prediction_lowered及固定组汇总都校验。
- native U1M和四份expected验证绑定同一包与同一oracle；它们是诊断样本，不增加完整数据覆盖。F62-200K属于M100M。

任何缺失、运行中或身份不一致的证据只能输出`draft`，且 `local_acceptance_pass=false`。未指定`--draft`时拒绝创建报告。完整证据且门槛通过仅输出`local_gates_passed`，明确是本地验收；平台字段始终为 `verified=false`，accuracy/time score为空，时间目标通过状态为空。

用户已授权U/C/M全部用于优化。报告明确记录开发与验收可能重叠，不宣称query唯一、跨数据集独立或blind holdout。耗时是本地完整进程I/O口径；M/C若使用三列gold输入，其时间只作诊断。PGO的 `/dev/null`训练耗时不混入正式时间。

## 小测试

`build/evaluation-audit-selftest/check_campaign_candidate_report.py`只使用元数据和mock计数，不生成大数据。覆盖五次500M计数、错误binary/assets/ZIP、native命令、RSS与线程边界、错误行数、未绑定score reuse、不同重复输出、比较分组不一致、99.3等值拒绝及缺证据draft约束。

首轮真实draft在 `build/release/q64-campaign-draft-audit-v1/`：已有ZIP/PGO/源码/native证据均通过，当时只有U/M/C全量尚未齐全，未宣称通过。后续重新汇总必须新建目录，不修改这份时点记录。

## 时间与综合分同步报告

用户随后明确纠正：只有1B平台窗口的72秒才对应96分，100M平台窗口约12秒是对齐该目标的筛选参考。此前把本地U500M/M100M/C1B或平台100M秒数直接套1B公式的参考时间分全部撤回。原始CPU、准确度、内存和一致性证据不变。

报告只列本地单次完整进程CPU、RSS和准确度。已有历史对照注明时段及调用差异，单次差值不冒称受控配对或稳定加速；不计算方差或重复一致性。任何本地运行都不计算时间分或综合分，即使数据行数恰为1B也不套平台公式。平台实际时间分与综合分未验证时为空。100M平台约12秒是独立的用户给定筛选参考，不是本地门槛，也不是通用线性换算。

`build/release/q64-campaign-time-draft-v1/`的旧换算已标注撤回，只保留其原始CPU/准确度证据。统一更正记录见`build/release/timing-scope-correction-20261104/`。后续新报告表格明确写“平台时间分未实测”，不再显示任何本地参考时间分。
