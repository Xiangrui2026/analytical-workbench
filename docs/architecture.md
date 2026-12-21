# ChemPilot 的模块与记录边界

## 改动入口

| 工作 | 实现 | 核对 |
|---|---|---|
| 跨基质的组合设计 | lab/assay_design.py 负责模型协议，assays.py 负责目标及单位，assay_plan.py 生成物料和规程，assay_readings.py 计算信号 | 内部使用 x1 至 x8，与模型给出的名称隔离。复用仅替换各 x 的输入浓度。原理、组分列表、单位、校准上限及折算关系均冻结 |
| 新方法或目标 | lab/catalog.json、profile.json、protocol.py，src/domain/catalog.cpp 和 data/methods.tsv | 定义单位、范围、选择性边界、SOP、分样、库存、干扰与来源。为每个通道检查自动与手工分支 |
| 仪器与误差 | lab/simulation.py、titration.py、endpoint.py、optics.py | 误差流按阶段和重复编号隔离。终点估计只能读观测量。测试已知量、失配与回退 |
| 处理与比较 | lab/measurement.py、review.py、planner.py、benchmark.py | 记录校准、空白、回收、独立核查和重复性。保留被拒结果，配对比较相同种子 |
| 试样处理 | lab/sample_path.py、measurement.py、optics.py | 每通道分样、稀释和处理路径。模拟损失与空白先影响响应，保留原始读数。与配液记录分开 |
| 自动设计 | lab/design_contract.py、design_loop.py、src/autodesign.cpp、pilotpages.cpp | AI 负责候选、选型和判断，计算引擎提供证据。默认连续完成模拟、独立评价和预实验。分步操作可选。中断只续当前步骤 |
| 设计与复用 | src/domain/project.cpp、routine.cpp、src/storage/registry.cpp | 区分设计快照、批准、批次、测量。复用只更新样品字段、备料与当批顺序 |
| 本地存储 | src/store.cpp、src/storage | SQLite 迁移、事务和修订冲突。迁移前备份，用 tests/storage.cpp 保留旧数据与回滚用例 |
| 界面与网络 | src/workspace.cpp、按任务拆分的页面、src/network.cpp | 只发已说明的任务、参数和汇总。LLM 参与设计与判断，实验由工作流控制，批准权归操作人 |
| 导出 | src/report.cpp、src/reporting、tools/verify_bundle.py | 临时目录写完再提交。原始 JSON 保存读数、人工输入与计算结果，CSV 与 PDF 可复核。复算按原始来源重放 |

## 界面响应与归档

src/activity.cpp 提供固定在工作区上方的进度和错误栏。src/taskfeedback.cpp 将本地命令和模型回合映射至阶段说明。计时用单调时钟。异步回调驱动真实阶段变化，动画只表示正在等待。Qt 网络服务出错后，已经保存的设计请求可以继续。运行时检索失败会降级为直接设计，用户主动取消则停止。

归档先在主线程保存批次、读取来源和字体，再把只读快照交给工作线程排版、输出和校验文件。工作线程不持有 SQLite 连接或窗口。完成后由主线程记录归档位置。失败保留已有批次及原路径。更新内置文献表时若已存在用户保存的同 DOI 条目，保留用户条目的 ID 和笔记。内置编号仍可由资源表回查。

## 过程和版本

Qt 通过 src/lab.cpp 启动隔离的 lab/relay.py。一次进程接收一个 UTF-8 JSON 请求，返回成功标志和结果或错误。没有把模型文字当作命令执行的入口。批次逐次保存，已批准内容的变动使下游结果失效。批准记录与当批记录分别保存。方案停用不删除历史。

lab/lineage.py 记录方法契约、计算文件摘要和 Python 版本。修改计算模块须更新摘要清单，破坏兼容性时提升契约版本。已开始的批次保持同一计算引擎，复用时仅允许契约兼容的引擎通过新一轮核查。摘要用来发现意外变化，不能替代数字签名或权限系统。

先执行 README 的构建与测试命令。离线测试包括 Python 单元测试、Qt 脱屏交互、SQLite、回环模型服务和报告复算。新增功能同时提供异常路径和可复现输入。用 .clang-format 处理 C++，Python 使用 pyproject.toml 中的 Ruff 规则。Windows 本地打包脚本为 tools/package_windows.ps1，输入为同版 Qt 和 MinGW、已构建目录、指定校验值的嵌入式 Python 以及已暂存的 pypdf。目标须为空缺目录。

## 科研复核

用 `python tools/compare_controllers.py --n 180 --seed 68213 --out build/controllers` 对照固定步长、自适应和局部物料平衡等设置。只在合成数据中比较误差、耗时、回退和失败。方法间比较和失效诊断入口另见应用的研究页。模拟器与估计器共享化学假设，任何优势均须用独立实样检验。报告的适用范围以验证记录为限。外部事实优先查 data/papers.json 与 data/technical.tsv，新增资料保留 DOI、版本、阅读范围、采用位置和限制。
