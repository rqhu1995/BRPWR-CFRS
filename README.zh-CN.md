# 考虑故障车和现场维修的共享单车静态再平衡

[English](README.md)

本仓库包含第三篇论文 *A Cluster-First, Route-Second Decomposition Method
for the Static Bike Repositioning Problem with Broken Bikes and On-Site Repair*
的算法实现和实验脚本。模型联合规划夜间的车辆调运与现场维修，以最小化作业后
的期望用户不满意度。LaTeX 论文稿在独立仓库维护。

## 方法与代码

| 方法 | 代码 | 求解范围 |
| --- | --- | --- |
| A | [Gurobi 封装](experiments/benchmark_gurobi/run_gurobi.py) | 对完整实例求解时间索引混合整数线性模型，调用独立仓库 [BRPWR-Gurobi 的 no-emission 分支](https://github.com/rqhu1995/BRPWR-Gurobi/tree/no-emission)。 |
| B | [HGSADC-SBC](pipeline/routing/hgsadc_sbc/) 和[批处理入口](experiments/main_comparison/orch_method_b.py) | 在完整实例上联合求解调运车和维修人员的路径。 |
| C | [HGS-EUC](pipeline/clustering/hgs_euc/)、[HGSADC-SBC](pipeline/routing/hgsadc_sbc/) 和 [Python 驱动程序](pipeline/driver/run_end_to_end.py) | 第一阶段根据估算的不满意度降幅划分站点，第二阶段对各簇分别求解路径，默认每簇配置一辆调运车和一名维修人员。 |

Python 驱动程序直接从 HDF5 读取各簇的站点属性、行程时间和库存评价表，
为每个子问题保留车库，并用独立进程求解各簇。

## 实验数据

500 站及以下的实例沿用 Hu、Szeto 和 Ho（2025）的数据，其来源为 Ho 和
Szeto（2017）的 Citi Bike 算例。800、1,000 和 2,000 站实例从曼哈顿与布鲁克林
共 2,117 个 Citi Bike 站点中抽样，使用 OSRM 驾车路径重新计算非对称行程时间。
扩展用户不满意度函数（EUDF）基于历史租车率与还车率计算，采用 Kaspi、Raviv 和
Tzur（2017）的方法。[Hu 等（2025）](https://doi.org/10.1016/j.tre.2025.104155) ·
[Ho 和 Szeto（2017）](https://doi.org/10.1016/j.trb.2016.11.003) ·
[Kaspi 等（2017）](https://doi.org/10.1080/0740817X.2016.1224960)

| 用途 | 站点规模 | 实例文件 |
| --- | --- | --- |
| 第一阶段参数校准 | 60 | `data/n60/instance_seed999.h5` |
| 小规模基准比较 | 60、200、300 | `data/n<N>/instance_seed<S>.h5`，每个规模五个实例 |
| 大规模比较 | 400、500、800、1,000、2,000 | 同上，每个规模五个实例 |
| 问题参数实验 | 大规模比较涉及的规模 | 基于原实例调整作业时限、车辆容量、故障车比例系数或目标簇大小 |

主要对比实验及问题参数实验使用实例种子 `100–104`。实例种子用于定位输入文件，
算法种子用于控制同一输入上的单次求解。调整故障车比例系数 `r` 时，脚本将各站的
初始故障车数改为 `round(r × max(0, target_usable − current_usable))`，
并以剩余车位数 `capacity − current_usable` 为上限。

OneDrive 数据包 [`Paper3-BRPWR-CFRS-Data.zip`](https://1drv.ms/u/c/a3923f0dde9a4535/IQDUIn3sS95dR6fWwCyZyHbyAVHtk2n1Sq4UZ2XAtflILsk) 的 `data/` 目录包含 40 个正式对比实例、
1 个 60 站校准实例及 1 个六站示例。将数据包解压到仓库根目录，使 `data/`
与 `CMakeLists.txt` 同级。
Git 仓库和代码压缩包包含[第一阶段配置](data/scripts/stage_a_largeN.ini)
及[方法 B 单机脚本](data/scripts/run_method_b.py)。
原始实验结果保存在实验服务器。较早的参数校准图表和验证记录可在
[归档版本](https://github.com/rqhu1995/BRPWR-CFRS/tree/94b8ddfb43f92354bc47aec613d0d30c649c7662)查看。
[定稿参数](results/final_tuning/final_params.json)和[验证报告](experiments/validation/)
随代码做版本管理。

### HDF5 数据结构

每个实例对应一个 HDF5 文件。`N` 为站点数，不含车库。`Cmax` 为实例内最大的
站点容量。库存和容量以辆计，行程时间和作业时间均以秒计。

| HDF5 路径 | 内容 |
| --- | --- |
| 根属性 | `schema_version=1`、`units_time=seconds`、`num_stations`、`capacity_max`、`source_raw` 和 `generated_at` |
| `/depot`、`/stations` | 车库元数据及长度为 `N` 的站点属性数组。站点字段包括 `station_id`、`name`、`latitude`、`longitude`、`capacity`、`current_usable`、`target_usable`、`current_broken`。由旧格式转换的实例可能缺少坐标。 |
| `/time_matrix` | `(N+1) × (N+1)` 的行程时间矩阵。第 0 行和第 0 列为车库，第 `i+1` 行、列对应站点数组下标 `i`。 |
| `/eudf/dissat_table`、`/eudf/bcrf_truck`、`/eudf/bcrf_repair` | 三个数组的形状均为 `N × (Cmax+1) × (Cmax+1)`，依次以站点下标、可用车数量 `p` 和故障车数量 `b` 索引。分别保存 EUDF、调运车效益成本比及维修人员效益成本比。不满足 `p+b ≤ capacity` 的位置以 `NaN` 填充。 |
| `/eudf/linear_diss/<i>` | MILP 近似 EUDF 所用的拟合平面，按从 0 开始的站点下标存储。列为 `p,b,alpha,beta,gamma,slack`。 |

`clusters.json` 中的站点编号是从 1 开始的时间矩阵下标。
`/stations/station_id` 则保存来源数据中的站点编号字符串。

[build_instance_h5.py](scripts/build_instance_h5.py) 将旧格式封装为上述 HDF5。
其中 `paper1` 读取第一篇和第三篇共用的文本格式，包括以制表符分隔的
`station_info_<N>.txt` 和 `time_matrix_<N>.txt`、以空白分隔的
`dissat_table_<i>.txt`、`BCRF_<i>.txt` 和 `BCRFR_<i>.txt`，以及以
逗号分隔的 `linear_diss_<i>.txt`。`i` 是从 1 开始的站点行号。
`paper2` 读取无维修场景的 `station_data.csv` 与 `duration_matrix.csv`，
将分钟转换为秒，只填充 EUDF 的 `b=0` 切片。第三篇维修实验使用完整的二维库存表。

## 构建及运行示例

以下构建命令使用 Linux、支持 C++20 的 GCC、CMake、Ninja、HDF5 C 库及头文件，
以及带开发头文件的 Python 3.10 或更高版本。其余 C++ 依赖由 CMake 下载。
Python 绑定的编译与驱动程序的运行使用同一个 Python 环境。仓库内的 CMake 预设
写有实验服务器专用的编译器路径。macOS 上需使用 GNU GCC，Apple Clang 与 libc++
的组合无法编译路径求解器的计时代码。

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install h5py numpy pandas
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++ -DPython_EXECUTABLE="$(command -v python)"
cmake --build build --parallel
```

OneDrive 数据包内的 `data/smoke/6_1.h5` 取自第一篇公开数据中的六站实例，
用于验证数据读取、聚类及路径求解流程。

```bash
python scripts/inspect_h5.py data/smoke/6_1.h5 --ls
PYTHONPATH=pipeline python -m driver.run_end_to_end \
  --instance "$PWD/data/smoke/6_1.h5" --output-dir results/smoke \
  --num-stations 6 --num-clusters 2 --min-cluster-size 2 --max-cluster-size 4 \
  --stage-a-vehicle-capacity 25 --route-time-budget 7200 --seed 42 \
  --max-workers 2 --ga-time-limit 2 --nb-iter-no-imp 100
```

运行完成后生成 `clusters.json`（分簇及第一阶段指标）、
`per_cluster.csv`（各簇第二阶段的目标值、可行性及用时）和
`summary.json`（运行配置、计算预算和路径求解汇总）。
`--resume-from` 可复用已有分簇，并从 JSON 记录的路径读取原 HDF5 实例。路径求解输出的
`dissat` 和 `stage_b.aggregate.total_dissat` 分别记录各簇及全实例的原始 EUDF
之和。`obj_val` 在两倍 EUDF 之和上加计用于打破平局的微小时间项和容量违约惩罚。
排放量作为诊断指标输出，目标权重为零。对比表脚本采用方法 A、B 的
`obj_val` 与方法 C 的 `stage_b.aggregate.total_obj`。

路径求解的冒烟测试需要外部实例，其余三个 C++ 测试可直接运行。

```bash
ctest --test-dir build --output-on-failure -E '^hgsadc_sbc_smoke$'
build/tests/hgsadc_sbc_smoke data/smoke 6 1
```

六站示例也可由公开源文件直接生成。

```bash
git clone --depth 1 https://github.com/rqhu1995/BRPWR-Gurobi.git ../BRPWR-Gurobi
python scripts/build_instance_h5.py --source paper1 \
  --from ../BRPWR-Gurobi/resources/datasets/6_1 --to data/smoke/6_1.h5
```

## 实验入口与结果

| 入口 | 实验与输出 |
| --- | --- |
| [run_gurobi.py](experiments/benchmark_gurobi/run_gurobi.py) | 方法 A。用 `--brpwr-root` 和 `--python` 指定外部求解器仓库与 Gurobi 环境的 Python 解释器。正式求解需要无规模限制的学术或商业许可证。输出含上下界和 MIP gap 的 `result.csv` 及 `run.log`。 |
| [run_method_b.py](data/scripts/run_method_b.py)、[orch_method_b.py](experiments/main_comparison/orch_method_b.py) | 方法 B。单机脚本写入 `--csv` 指定的路径。批处理脚本为每个实例与算法种子的组合生成 `cell_n<N>_inst<S>_algo<A>.csv`。 |
| [orch_method_c.py](experiments/main_comparison/orch_method_c.py)、[orch_method_c_two_phase.py](experiments/main_comparison/orch_method_c_two_phase.py) | 方法 C。可直接求解单个组合，也可分两批调度聚类和路径任务，再合并各组合的结果。 |
| [fixed_budget_ofat.py](experiments/tuning/fixed_budget_ofat.py)、[problem_configs/](experiments/problem_configs/) | 第一阶段算法参数校准和问题参数实验。定稿参数位于 [results/final_tuning/](results/final_tuning/)。 |
| [generate_eatsguard_effective_tables.py](scripts/generate_eatsguard_effective_tables.py) | 从 `results/final_600s/` 和 `results/final_600s_eatsguard/` 汇总对比表及校验结果。 |

基准作业参数为每辆调运车容量 `Q=25` 辆、每条路径作业时限 `T=7200` 秒、
装卸每辆单车 60 秒、现场修理每辆 300 秒。主要对比实验的计算预算是 600 秒，
方法 B 和 C 各使用 20 个算法种子。校准后的第一阶段计算时限为 120 秒。方法 C
按总计算预算扣除第一阶段实际用时，为各簇分配第二阶段时限，并设有最小时限。
指定 `--total-budget` 时，第二阶段进程数至少应等于簇数。

批处理脚本含有实验服务器专用路径。迁移实验环境时需配置相应的数据路径、
Python 解释器和计算节点。单实例驱动程序可通过命令行接受显式路径，独立运行。
