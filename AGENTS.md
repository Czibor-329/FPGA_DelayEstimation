# 提交包评测

以后运行提交包性能或准确度测试时，统一使用`src/testbench/` 测试台源码；本地工作目录仍为项目根目录的 `testbench/`。可通过页面或本机 `POST /api/jobs` 提交任务。两列请求和校验信息保存于 `testbench/inputs/`，每次测试的状态、计时、评分和日志保存于 `testbench/runs/<id>/`。已有历史回执保留原位。
