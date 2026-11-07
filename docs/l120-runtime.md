# L120 独立生产候选：编译与待验收状态

2026-11-04 当前状态为 `compiled_waiting_native_window`。只进行了静态实现、独立静态审查和 CPU6 编译；尚未执行等价程序、native、PGO或大计时。主任务 Q64 U500M 五次正式窗口期间保持无测试/模型执行，等待明确通知后继续。

新宏 `RING_ENDPOINT_LAZY120` 使用 `src/components/endpoint/endpoint_lazy120_runtime.hpp`。若同时定义 `RING_ENDPOINT_ENVELOPE` 或 `RING_ENDPOINT_AXIS_LAZY56` 则编译失败；生产不会构造旧Q64 132MB向量，也不会重复加旧增量。原 Q64、axis56 头文件保持原字节，可按原宏重建。L120 是精确120shape新模型，不是保持Q64量化输出的无损压缩。

120形状严格为Q64原前64项加axis56后56项；新lookup为25×49，SIMD门使用非零位移、|dx|<13、|dy|<25，允许对角形状。其余固定26/24候选、signed child差额、原类q/q+4、fee/change、winner证书、empty→0和max正部均继承已验证的axis代数合同。查询复用永久packed C，普通min=C由构造逐行校验，不载入原型157MB probe。header的数据账为7,466,328B，相比Q64+axis的135,953,700B减少128,487,372B；进程RSS和时间尚未实测。

冻结原型 manifest SHA `d83f56b603c87b2bbb2f613e3320f320920eb5fcf46a9cb6765320f3e09a9cd3`，expected manifest SHA `5c54ed56cc42a81233f189a6d1ec7cb460f634f32a91bacd48db90ee23504345`；额外absolute-error身份审计SHA `f506ab220f2f77d6f94b3c786765a07966e24397dc9a28a34b99505b7916f125`。数据使用、准确度和全部expected身份见 `docs/l120-experiment.md`。

生产编译目录为 `build/experiments/endpoint-runtime-lazy120`。binary 2,595,912B，SHA `6e8b16389118f5b1c93988b29935f0eb28e34b6652d819e4a4055d48e8a4a370`。flags为DIRECT三个宏、CSV快路及LAZY120，无ENVELOPE/Q64/AXIS56；非PGO。manifest记录编译器、源依赖、参考和资产SHA。

独立静态审查通过的文件身份：

- header `ef4ff390f71d79f2ada26643176b7c6b4dda8fa913669ddc4d6adf932df15d7f`
- test `d860c41b6694706f2ef73c6fcca14416f72a4df73f1b593075f5a8aa9db88daf`
- estimate `f989ea981617ab72ce9b7af78c8dd98399d4206acb6a7ff9a427fb89531acfe4`

窗口释放后的固定步骤：

1. `tools/build_lazy120_runtime.py --out-dir build/experiments/endpoint-runtime-lazy120 --cpu 6 --audit`：工具先重新核对已编译依赖/二进制身份，再执行全部7,188,480 winner字节、629,544原型记录与独立full oracle、88,512原类字段、61,440门/尾查询、synthetic负分支和empty测试。当前不能把这些待执行项写成已通过。
2. `tools/validate_lazy120_runtime.py --binary build/experiments/endpoint-runtime-lazy120/bin/estimate --out-dir build/eval/endpoint-runtime-lazy120-development --cpu 6`：四份3.2M expected全字节比较，原生CLI、单线程、全进程RSS≤2e9，并收集初始化日志。
3. 两者通过后由主任务安排独立PGO及真实I/O比较；不得用非PGO小样本时间与既有PGO版本直接定输赢。协议见 `docs/performance-profiling-plan.md`。

当前没有新ZIP，原DIRECT和Q64包保持冻结；未提出平台72秒已达标的结论。
