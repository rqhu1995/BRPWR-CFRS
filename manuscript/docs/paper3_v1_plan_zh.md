# Paper 3 v1 计划(设计决策冻结后)

**日期:** 2026-04-20(2026-04-21 修订:U1/D4 由 Kaspi 2017 直接回答)  
**依据:** `design-decision.md`(v1 冻结,2026-04-15)+ `paper3_architecture_sketch.md`(v0 探索,2026-04-15)+ Kaspi et al. (2017)  
**内容:** 架构更新、W1 实现清单、Part D 实验方案、仍未决 questions。

---

## Part 1 — 架构 sketch 更新(v0 → v1)

v0 sketch 仍作为参考文件保留。以下是受影响部分的 diff。

### 1.1 Q7 与 Q18 的决策(工程细节,CC 直接拍板)

**Q7 — Bivariate 状态下的 dissimilarity matrix。**  
保留 Paper 2 的结构公式不变:
```
D_ij = alpha * T_norm + (1 - alpha) * (1 - P_norm)
```
把 `P_ij` 重新定义为**仅 usable transfer 的 bilateral EUDF reduction**——也就是从 station `i` 向 station `j` 移动 `min(usable_surplus_i, usable_deficit_j)` 辆 usable bike 带来的 EUDF 下降。

**理由:** Dissimilarity 衡量的是"两个 station 共处同一 cluster 的 pair-level 收益"。E-ATS 的三类 transfer 里,只有 usable transfer 是 pair-level 的——broken pickup 是 station↔depot,swap 是 single-station。Broken bike 密度与 swap 机会通过 cluster-level 的 E-ATS 评估进入(不进 pairwise dissimilarity),以及通过 post-hoc repairer 分配进入。这样 Paper 2 的 dissimilarity matrix 设计原封不动,只是把 bilateral potential 从 UDF 换成 EUDF。

**Q18 — EUDF 预处理 pipeline 的位置。**  
在 `paper3/data/preprocessing/` 建立独立的 Python 模块,包含:
- Paper 1 Appendix A 的 linearization LP(拟合 `alpha·p + beta·b + gamma` 超平面)。
- 生成 `dissat_table_i.txt` 和 `linear_diss_i.txt` 的脚本。
- 轻量 CLI,保证每个 instance 都可重现。

**理由:** Paper 3 只用 Paper 1 已有的 instance(A7),这个 pipeline 不会出现在实验的关键路径上。但必须在 repo 里以保证可重现性、dissertation 的溯源、以及 reviewer 要求新 instance 时的应急能力。放在 `data/preprocessing/` 让它与运行路径隔离。

### 1.2 E-ATS 设计(替代 v0 里的"ATS generalization"草稿)

Evaluation chain 的改动只在三处。HGS-EUC 的其他部分保持不变。

**EdgeScoreCache(三套并列 cache,对应 B5):**
- `usable_scores[surplus_idx][deficit_idx]` —— 沿用 Paper 2 的 2D matrix,用 EUDF-based first-marginal 打分。
- `broken_pickup_scores[station_idx]` —— 新增 1D 数组,移除一辆 broken bike 的 first-marginal EUDF 收益(score = ΔEUDF / t_load)。
- `swap_scores[station_idx]` —— 新增 1D 数组,一次 broken→usable 转换的 first-marginal EUDF 收益(score = ΔEUDF / repair_time)。

**Cluster time 公式(对应 B3,替代 Paper 2 的纯 MSS 时间 bound):**
```
cluster_time = MSS_time + depot_penalty + repair_time
```
- `MSS_time`: Paper 2 的 max-spanning star,active set = **{usable transfer endpoints} ∪ {broken-pickup sources}**。Swap-only station 不进 MSS。
- `depot_penalty = max(0, ⌈V_broken / truck_capacity⌉ − 1) × max_depot_round_trip`,其中 `V_broken` 是当前已 activate 的 broken pickup 总量,`max_depot_round_trip` 是当前 active stations 到 depot 往返时间的最大值。
- `repair_time`: repairer 的独立工时预算,不挤占 truck 时间。

每接受一个 transfer,三项都**增量重算**,feasibility 检查用的是最新的 cluster_time。

**E-ATS 两阶段(对应 B4):**
- **Phase 1**: 三类 transfer 进同一个 priority queue,按 `ΔEUDF / Δtime` 排序;per-type mutual exclusivity(每个 station 同时允许一个 usable、一个 broken-pickup、一个 swap)。
- **Phase 2**: 基于 Phase 1 后的 updated `(p, b)` state 做 dynamic m-th marginal rescoring,priority queue + lazy re-evaluation(复用 Paper 2 Phase 2 的模式,扩展到处理 bivariate 状态因 swap 改变的情况)。

E-ATS 内部**不引入 BCRF**(B4)。BCRF-like 的优先排序交给 Stage B 的 HGSADC-SBC。

### 1.3 v1 Pipeline 图

```
Instance 数据(stations 带 (p, b, target, capacity) + EUDF tables + travel times)
    │
    ▼
[预处理 —— 每个 instance 只做一次]
  - 全部 EUDF tables (dissat_table_i.txt) 载入内存
  - Polyhedral EUDF 系数 (linear_diss_i.txt) 载入内存
  - Travel time matrix 对称化(两方向取 max)
  - 构造 dissimilarity matrix: alpha * T_norm + (1 - alpha) * (1 - P_norm_usable)
  - 构造三套 edge-score cache(2D usable + 1D broken-pickup + 1D swap)
    │
    ▼
[Stage A —— HGS-EUC clustering,7200s 预算]
  复用 Paper 2:
    - K-medoids++ init、crossover、cluster-size repair、population/diversity、
      local search operators LS1-LS6、diversification
  Paper 3 新增:
    - E-ATS 用三类 transfer 评估每个 cluster
    - cluster_time = MSS + depot_penalty + repair_time
    - Objective = sum of cluster EUDF drops(CO₂ 不在此处优化)
  后处理:
    - 按 cluster broken-bike volume 做 proportional repairer allocation
    - Export: metadata.json + 每 cluster 的 station CSV + duration CSV
    │
    ▼
[Stage B —— per-cluster HGSADC-SBC,并行]
  最多 20 个 worker(ProcessPoolExecutor)。每个 worker:
    - 做 unit conversion(分钟 → 秒)+ station ID 重映射到 1..K
    - 用 refactor 后的 library API 构造 in-memory HGSADC-SBC instance
    - 调用 Solve(instance, params) → 返回 Individual
    - 每 cluster 预算:7200s solver 时间、1 truck、N_i repairer、全局 time budget
    - HGSADC-SBC 优化 EUDF + CO₂ 加权目标(Paper 1 原目标函数)
    │
    ▼
[结果聚合]
  - 总 EUDF reduction + 每 cluster 分解
  - 每 cluster 的 truck + repairer 路线
  - 总 CO₂(reporting metric)
  - Proxy 时间 vs 实际时间的 gap(C4 的诊断数据)
```

### 1.4 Friction points —— v0 → v1 状态

| v0 friction | v1 状态 |
|---|---|
| F1. Univariate vs bivariate 数据模型 | **仍是根本性的**,由 Part 2 Tier 2 的计划改动解决。 |
| F2. Paper 1 没有 programmatic API | **A8 决定 library 化后解决**。对应 T1.3。 |
| F3. Paper 1 `Args` 全局状态 | **A8 决定 library 化后解决**。对应 T1.1。 |
| F4. 时间单位(分钟 vs 秒) | **封装在 glue layer** (`unit_converter`)。只是工程问题,不影响 research。 |
| F5. Station ID 映射 | **封装在 glue layer** (`cluster_serializer`)。 |
| F6. Clustering 阶段 EUDF 数据可用性 | **解决:启动时全部载入内存**。 |
| F7. Per-cluster BRP solver 替换 | **A8 解决**。`solve_all_clusters.py` 的 dispatch 模式复用,内部换 solver。 |
| F8. Repairer-to-cluster 分配 | **B7 解决:post-hoc proportional**。Known gap 记在 C3。 |
| F9. 三类 transfer 的 edge cache 重构 | **B5 解决:三套并列 cache**。 |

**仍然存在的 research frictions**(即 v1 设计做了简化,由 Stage B 吸收、由 W3-W4 实验量化):C1、C3、C4、C5、C6。这些都是 documented limitations,不是 blockers。

### 1.5 Reuse/modification —— v1 最终版本

除以下条目外,其他与 v0 一致:

| 组件 | v1 状态 | 备注 |
|---|---|---|
| `evaluation/ats.*` | **并列新增文件** `evaluation/eats.*` | 不替换原文件;保留两者以便 regression test(D3) |
| `EdgeScoreCache` | **新增两个 1D 数组** | 原 2D matrix 不动 |
| `core/transfer.hpp` | **新增 `TransferType` enum** | 向后兼容扩展 |
| `problem/bike_clustering_problem.cpp` | **Dissimilarity 用 usable-only EUDF bilateral** | Q7 决策 |
| Paper 1 `Args` + hardcoded paths | **Library 重构** | Tier 1 |
| Stage B routing (`brp_model.py`) | **弃用** | 由 HGSADC-SBC library call 替代 |
| Clustering MILP | **扩展**(A3) | 只跑 50-100 站 instance |
| `BRPWR-Gurobi/` | **Vendored 作为 exact baseline** | 只用于 ≤50 站 |

---

## Part 2 — W1 实现清单

W1 = 架构冻结后的第一周。目标:de-risk HGSADC-SBC library 重构 + 跑完 D1/D2 两个 W1 验证实验。E-ATS 和 bivariate 数据结构改造是 W2+ 的范围。(D4 已由文献证明,取消实验;详见 Part 3。)

排序按依赖,不是严格的时间顺序。带 `⊕` 的可以与 library 重构并行。

### Tier 0 — 前置(0.5 天,可并行)

| # | 任务 | 文件 |
|---|---|---|
| T0.1 | 建立 `paper3/` top-level 目录:CMake superbuild、Python env、`config/`、`data/`、`experiments/`、`results/`、`scripts/` | 新建 `paper3/CMakeLists.txt`、`paper3/pyproject.toml` 或 `requirements.txt`、`paper3/.gitignore` |
| T0.2 | Vendor Paper 1(`BRPWR-HGSADC-SBC/Program/`)到 `paper3/pipeline/routing/hgsadc_sbc/`,作为独立 CMake subdirectory | 拷贝 Paper 1 源码;新建 `CMakeLists.txt` 作为 library target |
| T0.3 | Vendor Paper 2 的 HGS-UC 到 `paper3/pipeline/clustering/hgs_euc/`(先保持不变,W2 再动) | 拷贝 Paper 2 源码;调整路径 |

### Tier 1 — HGSADC-SBC library 重构(4-6 天,**关键路径**)

这是 W1 的主要交付物。每个子任务粒度都是"可以独立完成并测试"。工作量假设由一位熟悉 Paper 1 代码的开发者完成。

| # | 任务 | 工作量 | 要改的文件 |
|---|---|---|---|
| T1.1 | **删掉 `Args` namespace**。删除 `Args.h`/`Args.cpp`。新建 header-only 的 `struct SolverConfig`,承载约 17 个参数。`main.cpp` 把 CLI 解析到 `SolverConfig`;library caller 直接填 `SolverConfig`。 | 1 天 | 删除 `helpers/Args.h`、`helpers/Args.cpp`。改 `main.cpp`(第 10-37 行)。新建 `include/solver_config.hpp`。 |
| T1.2 | **Instance 路径参数化**。`Instance` 构造函数接收显式的 `std::string instance_dir`,不再拼 `"../Instances/" + ...`。保留文件名约定(`time_matrix_N.txt`、`dissat_table_i.txt` 等)。 | 0.5 天 | `Instance.cpp`(第 11-23 行)。 |
| T1.3 | **新增 in-memory Instance 构造函数**。重载 `Instance`,直接接收已填好的 `dist_mtx`、`networkInfo`、`dissatTable`、`priorityTable`、`priorityTableR`,跳过文件 I/O。这是 glue layer 要用的 API。 | 0.5 天 | `Instance.h`、`Instance.cpp`。 |
| T1.4 | **新增 library API wrapper**。建 `include/hgsadc_sbc.hpp`,导出一个 free function `Individual Solve(const Instance&, const SolverConfig&)`。功能对应当前 `main.cpp` 第 13-22 行,但不做文件 I/O,不碰任何 global。 | 0.5 天 | 新建 `hgsadc_sbc.hpp`、`hgsadc_sbc.cpp`。改 `main.cpp` 调用这个 wrapper。 |
| T1.5 | **输出路径参数化**。`FileHelper::saveResult` 变成 opt-in(CLI 仍然写文件,library caller 拿到 `Individual` 自己决定怎么用)。Library 路径不再依赖 `../Solutions/<date>/`。 | 0.5 天 | `FileHelper.h`、`Genetic.cpp`(调 `saveResult` 的地方)。 |
| T1.6 | **RNG thread-safety 核查**。确认 `Params::ran`(`std::mt19937`)完全封装在 `Params` instance 内。扫 `Genetic.cpp`、`LocalSearch.cpp`、`Population.cpp` 里有没有 static/global 随机使用。种子显式从 `SolverConfig::seed` 读取(新增字段)。 | 1 天 | `Params.h`、`Params.cpp`,以及 `Genetic`、`LocalSearch`、`Population` 的核查。 |
| T1.7 | **Station subset 的 invariant 验证**。通过 in-memory 构造函数传入 Paper 1 instance 的一个 cluster 子集,确认 `Individual::buildIndividual`、`greedyAssignmentForTrucks`、`greedyAssignmentForRepairman` 不依赖"station ID 是全网 1..N 连续"这一假设(而是 cluster size)。 | 1 天 | 通读 + 针对性测试。任何假设"N = 全网 stations"而不是"N = cluster size"的 1..N 循环都要改。 |
| T1.8 | **CMake library target**。在 `CMakeLists.txt` 里把 `hgsadc_sbc` 同时作为 shared/static library 和 CLI executable 导出。 | 0.5 天 | `pipeline/routing/hgsadc_sbc/CMakeLists.txt`。 |
| T1.9 | **Smoke test:library 调用跑完整 Paper 1 instance**。从磁盘构造 Instance,调 `Solve`,确认输出与 CLI 在同 instance 上用同 seed 的结果一致(RNG noise 允许范围内)。 | 0.5 天 | 新建 `paper3/tests/hgsadc_sbc_smoke.cpp` 或等价的 Python harness。 |

**Tier 1 总工作量:5-6 天**。这是 W1 的瓶颈。

**Tier 1 的风险提醒:**
- **T1.7 是最高风险项。** Paper 1 的 `trkRouteInit` 和 `rpmRouteInit` 从 `1..nbClients` 遍历,假设每个 `i` 的 `dissatTable[i]` 都有效。Cluster 的 station index 是 1..K(compact)时,如果某个 cluster 形状特殊,细微 bug 可能只在某些情况下出现。D1 实验是正确性的 gate。
- **T1.1 删除 Args** 涉及 ~17 个变量。用编译错误当 checklist:删 `Args.h`,编译,挨个修。智力风险低,体力活。

### Tier 2 — Glue layer 脚手架(1.5 天,可 ⊕ 并行)

这些可以在 Tier 1 收尾期间做 stub。

| # | 任务 | 新建文件 |
|---|---|---|
| T2.1 | **EUDF loader**。Python module,把 per-station 的 `dissat_table_i.txt` + `linear_diss_i.txt` + `BCRF*.txt` 全部载入 NumPy 数组,memoize。 | `paper3/pipeline/glue/eudf_loader.py` |
| T2.2 | **Unit converter**。统一的 min↔sec 转换。在 clustering output → HGSADC-SBC input 的边界强制执行。 | `paper3/pipeline/glue/unit_converter.py` |
| T2.3 | **Cluster serializer stub**。只定签名:接收一个 cluster(station 子集 + sub-matrix),产生 T1.3 新构造函数需要的 in-memory instance struct。具体实现推到 W2(E-ATS 落地之后)。 | `paper3/pipeline/glue/cluster_serializer.py` |

### Tier 3 — 下游工作的 skeleton(0.5 天,可 ⊕ 并行)

| # | 任务 | 文件 |
|---|---|---|
| T3.1 | 在 `hgs_euc/include/evaluation/` 建空的 `eats.hpp`、`eats_utils.hpp`。Placeholder `SelectActivatedTransfersExtended(...)`。 | W1 不实现。 |
| T3.2 | 建 `paper3/experiments/validation/`,为 D1-D3 建空目录。 | 对应的 `results/` 目录。 |

### W1 末期交付

1. `paper3/` 能编译:HGSADC-SBC library target + CLI executable。
2. Library 在完整 Paper 1 instance 上通过 smoke test(T1.9)。
3. D1、D2 实验跑完,报告入库(见 Part 3)。
4. Glue layer stub 能编译/import,完整实现是 W2 scope。

---

## Part 3 — Part D 验证实验(W1 范围:D1/D2;D4 已由文献证明)

D3 是 W2 任务(需要 E-ATS 已实现);D4 已由 Kaspi 2017 直接证明,不再运行。此处保留对应小节以备溯源。

### D1 — HGSADC-SBC 在小 cluster 上的稳定性

**目标:** 确认 HGSADC-SBC 在 40-station 子集上(也就是 per-cluster 调用的 regime)能产生稳定、快速的解。

**前置:** T1.9 完成(library 在完整 instance 上通过 smoke test)。

**Setup:**
- Base instance:Paper 1 的 200 站 NYC instance(或已有 EUDF tables 的最大规模 instance)。
- 固定 cluster sampler 的随机种子(可重现)。采样 20 个互不相交的 cluster 候选:
  - 每个 40 个 station,从非 depot 的 station 里无放回均匀抽取。
  - 每个 cluster 的 travel sub-matrix 都包含 depot(index 0)。
- 每个 cluster 提取:40×40 子时间矩阵(加 depot 的行列)+ per-station EUDF tables + BCRF/BCRFR tables。
- 固定 per-cluster 参数:1 truck、1 repairer、vehicle capacity 25、repair time 300s、loading time 60s、time budget 3600s。
- 每个 cluster 跑 HGSADC-SBC library call,60 秒 wall-clock 限制,5 个不同 RNG seed → 20 × 5 = 100 次运行。

**每次运行记录的数据:**
- Wall-clock 求解时间。
- 最终 objective value(EUDF + CO₂ 加权)。
- 是否撞到时间上限(GA 是 no-improvement 终止还是 timeout)。
- Route feasibility 检查(所有 route 从 depot 0 出发回到 depot 0;无 capacity 违反)。

**通过标准(对应设计文档 D1):**
- 20 个 cluster 的 median 求解时间 < 20s。
- 单个 cluster 内,5 个 seed 的 objective std < 5% of mean。
- Route feasibility:100% 运行产生合法 route。

**输出:** `paper3/experiments/validation/d1_small_cluster_stability/report.md`,含汇总表(per-cluster median time、objective std、feasibility count)+ 原始 CSV。

**失败处理:** 如果 median 时间 > 20s,W2 需要为小 cluster 调一个 `max_iter_no_improvement` 上限。如果 objective std > 5%,检查 GA 的 diversification 逻辑对小种群是否过度(Paper 1 的 `mu=25, lambda=40` 对 n=40 可能过大)。

### D2 — Cluster 上下文下的 depot 处理

**目标:** 确认 HGSADC-SBC 在"cluster 是更大网络的子集"这种场景下,正确处理了 cluster 的 depot。

**Setup:** 复用 D1 的 20 个 cluster 样本。不需要额外运行——D2 是对 D1 输出的 diagnostic。

**检查项:**
1. **输入矩阵结构。** 每个 cluster 的 in-memory `dist_mtx` 必须是 `(K+1) × (K+1)`(K=40 时就是 41×41),其中第 0 行/列是 depot 到各 station 的距离。
2. **Route 起止。** 对 `chromTRK` 和 `chromRPM` 中每条 route,确认第一个和最后一个元素都是 0(depot)。Paper 1 的染色体不显式编码 depot(隐式),因此要通过 `repositionSchemeVectorTruck[r][0].station == 0` 和 `repositionSchemeVectorTruck[r][last].station == 0` 验证。
3. **无 station-ID 越界。** 每个 cluster 的解里任何内部 index 都在 `[0, K]` 范围内。
4. **Depot 的 EUDF 贡献。** Depot 的 EUDF 贡献必须是 0——Paper 1 给 depot 设 `INT_MAX` capacity,任何对 station 0 的 dissat-table 查询都要有 guard。

**通过标准:** D1 的 100 次运行全部通过全部 4 项检查,0 违反。

**输出:** `paper3/experiments/validation/d2_depot_handling/report.md` —— per-check 的 pass/fail + 任何 edge-case 失败的跟进项。

**失败处理:** 任何一项失败都要在 Tier 1 内修掉(T1.7 最可能是凶手)再提交 W1。

### D4 — Polyhedral EUDF 系数性质(**已由文献证明,取消实验**)

**状态(2026-04-21 更新):** U1 已回答。`linear_diss_i.txt` 存的就是 EUDF 凸下包络的 supporting hyperplanes,**不需要跑 D4 实验**。

**溯源:** Kaspi et al. (2017), "Bike sharing systems: User dissatisfaction in the presence of unusable bicycles", §3–§4。直接证据:
- **Theorem 3 + Corollary 2**: 在 Assumption 1(`φ = 0`)下,EUDF 是 M♮-convex,因此 convex-extensible。
- **LP 约束 (4) 和 (6):** `α·I₀ + β·B₀ + γ ≤ F(I₀, B₀)` for all integer points in `θ` —— 每个拟合平面都被强制做 EUDF 的 **under-estimator**。
- **LP 目标 (5) + 约束 (7), (9):** minimize `s ≥ 0`,其中 `s = F(Ĩ₀, B̃₀) - (α·Ĩ₀ + β·B̃₀ + γ)`,严格保证平面不越过 EUDF。
- **式 (3):** 重建 `f̌(I, B) = max over all planes`—— max of affine = convex,合成的是凸下包络。
- **Table 5:** 绝大多数 station `gap = 0`;即便 `φ ≤ 5%` 打破 Assumption 1,相对 gap 通常 < 0.0002。Kaspi 的结论:"for any practical purpose, the convex polyhedral function can be considered as an exact description."

用户也确认 Paper 1 的 `linear_diss_i.txt` 是照这套 LP 模型生成的,不是别的近似。

**对下游的影响:**
- Tier 6(W2+)的 clustering MILP 可以**直接用 hyperplane 约束**:
  ```
  z_i ≥ α_k·p_i + β_k·b_i + γ_k     ∀ plane k ∈ {1, ..., K_i}
  minimize sum(z_i)
  ```
  最小化时 `z_i = max_k(...)` 自然达到。线性约束,不需要 SOS2。
- **不需要 grid-based SOS2 回退方案。**
- W1 节省 ~1 天,可以挪给 T1.7(station-subset invariants,Tier 1 最高风险项)。

### D3 —— 占位(W2 任务)

W2 完成 E-ATS 原型后,在 Paper 2 的原 50 站 instance 上强制 `broken_bike = 0` 跑一遍。比较 E-ATS 的 activated transfer set 和 cluster objective 与 Paper 2 ATS 的结果。**通过标准:** activated-transfer 完全一致(或数值等价),objective 差异 0.1% 以内。

如果不通过,Phase 2 改为 eager re-evaluation(对应 C5)。

---

## Part 4 — 仍未决 Questions(4 个)

v1 冻结后,剩下的这 4 项**只能靠实验回答**——再多纸面讨论也没用。

> **历史:** 原 U1(polyhedral EUDF 系数语义)已于 2026-04-21 由 Kaspi et al. (2017) 的 LP 公式直接回答——`linear_diss_i.txt` 就是凸下包络。见 Part 3 的 D4 小节。以下编号保持原状,跳过 U1。

### U2. HGSADC-SBC 在小 cluster 上的稳定性(Q10 / D1)

40 站 median 求解时间和跨 seed objective 方差未知。若 GA 对小 cluster tuning 不合适,per-cluster 参数需要调(很可能是 `mu`、`lambda`、`nbIterNoImp`)。**Gate:** D1 实验(W1)。**下游影响:** Stage B 的 per-cluster solver config。

### U3. E-ATS Phase 2 lazy re-evaluation 在 mixed transfer types 下的正确性(C5 / D3)

Swap 导致的 `(p, b)` 变动是否会破坏 Paper 2 的 lazy re-evaluation 模式,尚未验证。退路是 eager re-evaluation,慢但显然正确。**Gate:** D3 实验(W2,E-ATS 编码后)。**下游影响:** Phase 2 实现选型和 HGS-EUC 每代 wall-clock 时间。

### U4. Post-hoc repairer 分配的次优性幅度(C3)

Proportional-to-broken-volume 是启发式,与 joint optimization(我们不做)的差距未知。Dissertation 的 "limitations" 章节需要量化描述。**Gate:** W3-W4 实验,用专门设计的 instance(broken-bike 分布与 station 需求强度反相关)对比 Paper 3 vs Paper 1 holistic。**下游影响:** Dissertation 论述,不影响实现。

### U5. Cluster-time proxy 与真实 routing 时间的 gap(C4)

`MSS + depot_penalty + repair_time` 是 principled proxy,不是严格上界。Per-cluster feasibility 错配的频率和幅度未知。**Gate:** W3-W4 实验,对所有 Stage A 运行记录 per-cluster (proxy 时间, HGSADC-SBC 实际时间)。**下游影响:** Dissertation "limitations + future work"——如果 gap 特别大,W5+ 做 tighter proxy(超出 Paper 3 范围)。

---

## 总结

- **架构 v1** 已冻结。v0 sketch 作为参考保留;本文档是 delta。
- **W1** 主要是 HGSADC-SBC library 重构(5-6 天)+ D1/D2 实验。交付物很具体:一个可用的 library、通过的 smoke test、两份实验报告。
- **4 个未决问题**,全部只能靠实验回答(W1、W2 或 W3-W4)。原 U1(polyhedral 系数语义)已由 Kaspi 2017 回答。
- 大部分 v0 friction 被设计决策解决。剩下的(C1、C3、C4、C5、C6)是 documented limitations,不是 blockers。
- **Q7 决策:** 保留 Paper 2 的 dissimilarity 公式;`P_ij` 重定义为仅 usable transfer 的 EUDF bilateral reduction。
- **Q18 决策:** EUDF 预处理 pipeline 放在 `paper3/data/preprocessing/` 作为 vendored Python 模块——不在运行关键路径上,但可重现。
