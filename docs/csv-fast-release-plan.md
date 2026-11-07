# CSV-only 可复现打包准备

当前为 **prepared_static_only**：仅核对小源码、构建清单和历史提交，准备工具；没有生成 ZIP、解包、读取大资产/旧ZIP作哈希，也没有运行估计器。执行必须等待 Q64 U500M 五次正式窗口结束及主任务通知。

冻结二进制为 `build/pgo/csv-tail-01/bin/estimate`，2,542,664B，SHA256 `2b6cbfc98333e8a65a82b5b27bae9f192d1e20ee72324531f16abdf4e667ce2d`。PGO manifest 为 complete，训练只有同一两列 U1M 与 public；不将PGO训练日志中的 `/dev/null` 时间当性能证据。

## 精确源码对应

manifest中全部 **62 个编译依赖**，以及记录的 `tools/build_pgo.py`，逐文件原始字节SHA均与精简仓提交 **`5ce1a044adf345de7a437d23dffac534e4bbf32f`** 完全一致。当前L120提交不参与该对应关系；打包工具从明确的历史commit读取依赖，不要求当前工作树回退，也不复制当前estimate冒充CSV构建源码。

唯一尚未恢复的是非编译输入 `docs/optimization-plan.md` 的当时工作树文本。manifest记录SHA `04f44401179d13d78058e9a564551477e3fd2e15a3759d15c1b47f7d8894a6f2`，当前已检查的提交版本和现存快照未发现相同字节。它不属于62个C++依赖，也不改变已记录的PGO输入清单。工具明确记录 `text_archived=false`，保留原policy SHA、角色摘要、精确训练输入、命令和日志，不宣称恢复了该文本。完整git archive中的该文档只是5ce1a04提交内容，不声称等于缺失的build-time policy。

静态首次核查记录在 `build/release-plan/csv-fast/source-audit.json`；其中 policy 项 mismatch 正是上述限制，62个编译依赖和构建器均exact。可再次只读核对：

```sh
python3 tools/package_pgo_release.py --plan tools/release-plans/csv-fast.json --audit-sources
```

该模式只读取构建manifest和约1.6MB源码/构建文件，不读取二进制、资产、数据、profile或ZIP。

## 窗口释放后的打包步骤

`tools/package_pgo_release.py` 是参数化独立工具；复用已有 `package.py` 和Q64包装器中已使用的归档/压缩记录校验函数，不修改已冻结Q64包装证据。配置为 `tools/release-plans/csv-fast.json`，同时绑定PGO manifest SHA、binary SHA和历史源码commit。

在仓库根目录、Linux/WSL执行：

```sh
taskset -c 6 python3 tools/package_pgo_release.py \
  --plan tools/release-plans/csv-fast.json --execute
```

工具会拒绝已存在的目标，依次完成：

1. 核验冻结binary、全部manifest依赖/构建器、两份训练输入身份及原训练单线程/RSS/退出证据。
2. 归档exact matched source、完整5ce1a04 commit、原manifest/日志/所有PGO profile与policy限制记录；profile逐个检查bytes/SHA，原始构建命令保留，不宣称已进行bit-identical重编译。
3. 由 `package.py` 只替换 `bin/estimate`，保留模板资产的完整压缩local records；再逐记录SHA比较、全ZIP CRC/成员集合/非加密/大小≤104,857,600B校验。
4. 验证ZIP binary mode0755、成员安全相对路径/大小/无符号链接/无特权位，再以独占新建文件安全解包；逐个核payload SHA与PGO资产清单。WSL挂载实际mode可能显示0777，报告会区分ZIP mode与实际mode，不冒称相同。
5. 前后核验first DIRECT、Q64 ZIP和原模板未改变；生成完整provenance与release JSON。此任务不执行估计器，也不提交平台。

固定输出：

- `dist/candidates/ring-csv-fast-20261104.zip` 及 `.json`、`.release.json`
- `build/release-provenance/csv-fast/{manifest-matched-source.zip,git-5ce1a04.zip,build-evidence.zip,provenance.json}`
- `build/release-smoke/csv-fast/bin/estimate`、相邻assets及 `extraction.json`

## 原生验证及平台可交付条件

用户最新要求本地每候选、每份数据只评测一次，覆盖此前重复和配对计划。该CSV binary已经在 `build/eval/csv-tail-u01-1m/summary.json` 完成两列U1M验证，输出SHA `ef20296954364a6d4589ab289626b16f3c88b183ed3a41d17d249036fbcfc184`，与DIRECT原生U1M完全相同；public及小格式/边界数据也已有合格记录。包内binary/资产全字节核验后继承这些数值证据，不因为新路径或解包而重跑U1M。

C尚未评测U100M，因此安全解包后的 **CSV ZIP binary与相邻assets** 可在主任务明确独占窗口后原生运行U100M一次，同时完成新包native调用验证和单次性能筛选；预期输出SHA为 `d51431da61f337174faf2695e3a7a7b2bb16f2cb567cda4b7f6ff7f6bc5e289b`。D沿用已有U100M首轮，不再次运行；两个结果不同时段，且旧D首轮使用显式graph/model参数，应如实记录为历史非同步对照，不称paired或严格同窗口因果证据。评分/哈希在估计器计时外。若有调用/输出差异，停止晋升并保留原包。

打包及这一次原生U100M验证通过后，CSV-only才具备完整本地调用链证据。PGO训练是构建步骤，不作为重复评测或性能结果。当前平台time score为null；100M约12s只是平台筛选目标，不是本地gate，不作1B公式换算。实际1B平台72s才对应用户的96分目标；本包是否达到该结果尚无证据。
