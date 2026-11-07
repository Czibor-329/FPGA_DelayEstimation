# V/H 输出 default-init：默认关闭候选，完整字节审计已通过

范围仅限 `family_direct::Tables::desc` 的字节向量和 `hcorecost_fast::Tables::value` 的 packed 3B `Entry` 向量。现有 `HugeAllocator` 及 C、ring、其他向量不变；候选宏应默认关闭。实现会用局部 allocator 包装器，仅把零参数 `construct(p)` 从 `U()` 改为 `U`，显式值、复制与移动构造仍正常转发，分配/释放继续使用原 arena。

完整覆盖条件：V 每 sign 有 346,944 points，恰为完整 64-point tiles，转置写出每个 point 的全部 288 个 4B descriptor；H 每 sign 有 201,760 points，最后一 tile 为 32，`store_packed` 恰写每个有效 point 的 288 个 3B Entry。两者均在任何查询前完成。总覆盖为 1,148,000,256 B，不能扩展此结论到需要初始零值的其他容器。

2026-11-05 在 mmap 候选未获速度收益后，已按授权将宏 `RING_EXPAND_NOINIT` 接入上述两个类型声明；一次小 ASan/UBSan 夹具及一次实际完整 V/H 字节审计通过，尚未运行该候选估计器或替换发布包。

当前文件：

- `src/tables/expanded_noinit_allocator.hpp`：生产候选 allocator 包装器，默认基类仍为原 `HugeAllocator`。原全局 allocator 文件未修改。
- `tests/expand_noinit_allocator_equivalence.cpp`：直接包含生产包装器并静态核对两个实际容器类型，使用真实 H Entry；两种 poison、uint8/Entry 两类型，检查 default-init 不写 payload、显式值与复制仍保持语义；用现有 V 转置和 H packed store 对照独立标量字节序，覆盖 V 64/128 points 和 H 32/64/96 points、首尾保护与分配/释放。
- `tools/build_expand_noinit_audit.py`：新目录中只执行一次小 ASan/UBSan 夹具；不加载模型资产，不运行估计器。
- `tests/expand_noinit_fullbytes.cpp` / `tools/build_expand_noinit_fullbytes.py`：实际生产 noinit V/H 各展开一次，同时逐 tile 生成原算法参考并 `memcmp` 全部 descriptor 字节。只保留一份完整 V/H 表和小参考 tile；没有 C/ring、第二份完整表或大型 CSV 输出。工具绑定已完成小夹具、22 个固定资产及源码前后身份，并核对与历史完整字节审计相同的 CRC64。

较早的 `tools/experiments/default_init_allocator_candidate.hpp` 只保留为方案草稿，当前测试与生产不再依赖它。

小夹具证据为 `build/experiments/expand-noinit-audit-v1/manifest.json`：两种 poison、10 个覆盖场景、真实生产类型、显式值与复制构造均通过，监控单线程/RSS限制；不重复运行。数据内容不影响覆盖地址：选值与打包算法未改，仅最初的零填充被取消。非零初始内存夹具证明覆盖，实际全表审计补充所有固定数据的完整逐字节证据。

以下命令已获 root 批准执行一次并通过，不重复运行（WSL，仓库根目录）：

```sh
python3 tools/build_expand_noinit_fullbytes.py --out-dir build/experiments/expand-noinit-fullbytes-v1 --cpu 6 --execute
```

完整审计 manifest 为 `build/experiments/expand-noinit-fullbytes-v1/manifest.json`，SHA256 `b9448c2c6f90b1621ba65d519b962a98cf42fc069a188b58f9e217ecb24ba9c6`。35 个编译依赖和 22 个资产的起止身份一致；V 10,842 tiles / 799,358,976 B、H 6,306 tiles / 348,641,280 B 全部逐字节相同，累计 CRC64 分别为 `49860355810593842` 与 `11713261556524436131`，也与历史审计相同。监控峰值 RSS 1,310,437,376 B，线程数 1；所有进程正常退出。

该命令未重复小夹具；原始 seed 分 sign 释放，实测低于 2,000,000,000 B 限制。全审计 CPU 为 6.091525 秒；其中生产展开 V/H 为 1.376989829 / 1.075863110 秒。它们包含本审计的表处理顺序及参考扫描的缓存影响，不能用于速度排名或直接与 W 初始化对比。后续由 root 构建 fresh PGO、打包并运行新候选的单次 U100M 原生验收。

阶段 profile 的 V/H resize 总计约 0.298 秒只是这一阶段的上界。它包括匿名页首次触碰：去掉用户态零填充后，内核页清零/缺页成本仍会在展开写入阶段发生。因此不能假定节省 0.298 秒，也不能据此推算平台时间分。预期收益仅是避免重复用户态 store；实际收益可能很小或没有。
