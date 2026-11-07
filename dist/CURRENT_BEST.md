# 提交包索引

当前版本为 **TES-NET-REPAIR-N120-32**。已修复直接 Net、参考求解器、空格解析和特殊行整批回退，并扩大内存余量、补齐测试台验收。

按 5 个候选的完整旧 U1B 条件综合分筛选，交付包随后完成同一旧 U1B 五轮测试，输出 SHA-256 全部一致。准确度 **99.414885422**（相对原包 **+0.002218873**）；五轮平均完整 CPU **38.789014 秒**，条件综合分 **99.208666554**。

新 U1B 完整进程 CPU **39.534029 秒**；无答案，不评分。十亿行输出查询字段、行序和整数格式通过全量核验。

[提交 ZIP](platform-trial/TES-NET-REPAIR-N120-32-U1B.zip) · [冻结源码](platform-trial/TES-NET-REPAIR-N120-32-U1B-source.tar.xz) · [详细报告](platform-trial/TES-NET-REPAIR-N120-32-U1B-report.txt) · [回执](platform-trial/TES-NET-REPAIR-N120-32-U1B-release.json)

有效近区策略：120 shapes。峰值 RSS 最大 1,905,557,504 字节；所有预测结果文件已删除。综合分使用仓库既有公式，本地五轮不等于平台验收。旧 U 非独立盲测，新 U 未做可达性筛选，详见报告。

默认 `python3 tools/project.py build` 重建并核对当前冻结 ELF。原研究源码差异备份在 `build/net-repair-20261106/root-before-sync/`；历史 ZIP、金标和测试回执保留。
