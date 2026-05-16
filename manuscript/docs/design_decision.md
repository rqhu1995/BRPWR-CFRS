# Paper 3 — CC Open Questions 回答 + v1 设计决策

**文档用途:** 回答 Claude Code 第一轮探索中提出的 25 个 open questions,形成 Paper 3 v1 的设计冻结点,供 CC 第二轮使用。

**核心原则:** Paper 3 的目标是"prepared for dissertation",不追求投稿。所有设计决策以 **6 周内可完成 + 学术上诚实(limitations 写清楚即可)** 为标准。遇到复杂权衡一律选最简方案,把复杂度降级为 known limitations 和 future work。

**填写日期:** 2026/04/15
**状态:** 🟩 已完成

---

## Part A:立即可答的工程/参数决策

### A1. (对应 CC Q17) Paper 3 的 instance 数据格式

**我的决定:**
- [x] 全部用 Paper 2 的 CSV 格式

---

### A2. (对应 CC Q19) Paper 3 是否保留 CO₂ 作为第二目标?

**我的决定:**
- [x] 保留 CO₂(和 Paper 1 一致)

**备注:** CO₂ 只在 Stage B 的 HGSADC-SBC routing 阶段通过 weighted objective 进入。Clustering 阶段(E-ATS + MILP)只优化 EUDF,不考虑 CO₂。详见 B9。

---

### A3. (对应 CC Q20) Paper 3 是否保留 clustering MILP 作为 baseline?

**我的决定:**
- [x] 扩展 MILP,作为小规模 baseline(50-100 站)

---

### A4. (对应 CC Q21) `BRPWR-Gurobi/` 在 Paper 3 中的角色?

**我的决定:**
- [x] `BRPWR-Gurobi/` 是 Paper 1 的 exact solver 版本,保留作为原始问题的 benchmark

**备注:** 小规模(≤50 站)可作为 exact baseline;大规模跑不动,只用 HGSADC-SBC holistic 对比。

---

### A5. (对应 CC Q24) 总时间预算分配

**我的决定:**
- Stage A (HGS-EUC clustering) 时间预算: 7200 秒
- Stage B (per-cluster HGSADC-SBC) 每 cluster 时间预算: 7200 秒
- Stage B 是否并行: 是
- Stage B 并行度(max_workers): 20（各 PC 均有 32 个 nproc,Stage B 单个 cluster 只能使用一个 thread,所以并行是指同步求解多个 cluster 计算 makespan）

**备注:** 7200 秒是常规设置,实际基本没有一个能跑到这个时间。Paper 2 最慢 clustering 时间都小于 1h。

---

### A6. (对应 CC Q25) 实验是否对比 Paper 3 vs Paper 1(holistic) 在同一 instance 上?

**我的决定:**
- [x] 是,主实验之一就是 CFRS vs holistic 的对比

**备注:** 小规模(≤50 站)对比 BRPWR-Gurobi(exact) + HGSADC-SBC(holistic heuristic);大规模(200+ 站)只对比 HGSADC-SBC(holistic heuristic),Gurobi 不参与。

---

### A7. (对应 CC Q22) 新 instance 的 EUDF table 生成 pipeline 是否可用?

**我的决定:**
- [x] Paper 3 只用 Paper 1 已有 instance 的扩展版,不造新 instance

---

### A8. (对应 CC Q8, Q9) HGSADC-SBC 集成方式:library 还是 subprocess?

**我的决定:**
- [x] Library(接受 W1-W2 花时间重构 Paper 1)

---

### A9. (对应 CC Q11) Per-cluster 的 truck 数量如何确定?

**我的决定:**
- [x] 每 cluster 固定 1 truck(v1 最简,和 Paper 2 一致)。复杂分配规则是 future work。

---

### A10. (对应 CC Q12) Per-cluster 的时间预算如何确定?

**我的决定:**
- [x] 全局 time budget(所有 cluster 使用同一个时间上限,因为并行)

**备注:** 每个 cluster 独立检查自己是否满足 time budget 上限,不是共享时间池。即每个 cluster 都有完整的 time budget,因为 Stage B 是并行执行的。

---

## Part B:E-ATS 核心设计立场(v1 冻结)

> 经过讨论,E-ATS 的整体设计立场已经形成。下面列出各组件的 v1 设计。

### B1. 根本立场:保留"每站单次访问"假设

**设计:**
- Clustering 阶段假设每个 station 在一个 cluster 内最多被 truck 物理访问一次
- 这与 Paper 2 一致,但与 Paper 1 原问题的多次访问自由度不一致
- 理由:
  - Paper 1 实验中极少看到单站被 truck 访问超过 2 次
  - Clustering 只是启发式,真实 routing 由 Stage B(HGSADC-SBC)在完整问题下重新决策
  - MSS 本身是宽松上界,已隐含时间富余
  - 在 clustering 阶段建模多次访问会大幅增加复杂度,边际价值低

**注意:** "单次物理访问"不意味着"单条匹配边"。一个 station 在 E-ATS 中可以有多条匹配边(Phase 2 的 one-to-many),但这些边对应的操作在一次物理访问中完成。

**已知 gap:** 写入 C1。

- [x] 确认 v1 设计

---

### B2. MSS 改造:bivariate 化,active station 定义扩展

**设计:**
- MSS 结构与 Paper 2 完全一致:以 depot 为 center 的 spanning star,每条 spoke 是 "depot ↔ active station" 的往返
- **Active station 定义扩展为:** 被 E-ATS 激活为 usable transfer 源/汇 **或** broken pickup 源的所有 cluster 成员
- **Swap-only station 不进 MSS** ——swap 由 repairer 完成,truck 不需要物理到达。Swap 的时间进独立 repairer 时间预算
- Station inventory 从 `x_current` 变为 `(p, b)`,影响 E-ATS 的 activation 判断和分数计算,但不影响 MSS 的拓扑结构(仍然是 depot-centric star)

**设计动机:**
- MSS 的语义是"truck 必须物理到达的 station 集合",depot 是 star center
- Broken pickup 的 source station 是 truck 必须到达的(否则 broken bike 拉不走),所以进 MSS
- Swap 由 repairer 完成,truck 不介入,所以 swap-only station 不进 MSS

**与 Paper 2 的关系:**
- Paper 2 MSS active set = usable transfer 的 activated endpoints
- Paper 3 MSS active set = Paper 2 set ∪ broken-pickup source stations
- 退化:broken bike = 0 时 active set 完全退化为 Paper 2
- [x] 确认 v1 设计

---

### B3. 时间预算的设计

**核心认知:** MSS 是 depot-centric 的 spanning star——depot 作为 center,每个 active station 有一条 spoke(depot ↔ station 往返)。这天然包含了"truck 从 depot 出发、回 depot"的 BRP 基础结构。

**设计:**

```
cluster_time = MSS_time + depot_penalty + repair_time
```

**1. MSS_time:**
- Bivariate 版 MSS,以 depot 为 center
- Active stations = 被 E-ATS 激活的 usable-transfer endpoints ∪ broken-pickup sources
- MSS 的 spoke 已包含每个 active station 到 depot 的往返
- 这天然 cover 了"最后一次回 depot"的时间成本

**2. depot_penalty(额外的中途 depot 返程):**

```
n_extra_return = max(0, ⌈V_broken / truck_capacity⌉ - 1)
depot_penalty = n_extra_return × max_depot_round_trip
```

其中:
- `V_broken` = E-ATS 当前已 activate 的 broken pickup 总量(bikes),**随 E-ATS 逐步接受 transfer 而增量更新**
- `max_depot_round_trip` = 当前 active stations 到 depot 往返时间的最大值
- **`-1` 的含义:** MSS 已经为每个 active station 算了 depot ↔ station 往返,其中至少一次可以吸收"broken bike 最后统一卸回 depot"的需要。只有当容量不够一次装完时,才需要额外中途返程

**设计动机:**
- `⌈V / C⌉` 是 truck capacity 约束下中途返回次数的物理下界
- Broken pickup 是 batch-able 的:少量 broken bike 不 trigger penalty(最后回 depot 时顺带);大量按容量下限算
- 不按"每次 pickup 累加一次 depot 往返"计——那会严重高估,导致 broken bike 多的 cluster 被错误拆散

**退化性质:**
- broken bike = 0 → depot_penalty = 0,退化为 Paper 2 纯 MSS
- broken bike 总量 ≤ truck_capacity → depot_penalty = 0,MSS 已 cover

**3. repair_time:**
- Swap 操作的 repairer 工时,走独立时间预算,不挤占 truck 时间

**已知 gap:** 这是 principled heuristic proxy,不保证严格上界。Stage B 的 HGSADC-SBC 吸收偏差。写入 C4。

- [x] 确认 v1 设计

---

### B4. E-ATS 的两阶段结构

**Phase 1:Static Greedy Matching**
- 三类 transfer(usable-to-usable / broken-pickup-to-depot / swap)进入同一个优先队列
- 统一按 `ΔEUDF / Δtime` 排序
- Greedy 选取
- **Mutual exclusivity 粒度:** 每个 station × 每类 transfer 最多被选中一次。同一 station 可以同时被 usable transfer + broken pickup + swap 选中(三类不互斥),但同一类型不重复
- **增量时间预算检查:** 每接受一个 transfer,重算 MSS_time + depot_penalty + repair_time,如果超 budget 则拒绝该 transfer 并继续尝试下一个
- Phase 1 结束后,每个 station 有 updated `(p, b)` state

**Phase 2:Dynamic Residual Rescoring**
- 基于 Phase 1 执行后的 updated `(p, b)` state,重新计算边际 EUDF 贡献
- 允许 **one-to-many 残余匹配**(与 Paper 2 Phase 2 结构一致):一个 surplus station 可以向多个 deficit stations 分发,一个有 broken bike 的 station 可以追加 broken pickup 量。物理上仍然单次访问,但匹配边可以有多条
- 使用 priority queue + lazy re-evaluation(Paper 2 Phase 2 的结构)
- 边际 EUDF 递减:每多转一辆 bike,ΔEUDF 下降(diminishing marginal returns)
- 同样做增量时间预算检查(每接受一个 transfer 重算 depot_penalty)
- 直到无正分数 edge 或时间预算耗尽为止

**不引入 BCRF:** BCRF 的精神(预留时间给性价比高的站)属于 routing 层,由 Stage B 的 HGSADC-SBC 处理。Clustering 阶段不重复这个逻辑。

**已知简化:** Phase 1 中三类 transfer 不互斥,但 usable transfer 和 broken pickup 共享 truck capacity,v1 不显式追踪(Paper 2 的 ATS 也不追踪 capacity)。写入 C6。

- [x] 确认 v1 设计

---

### B5. EdgeScoreCache 的结构

**设计:**
- 保留 Paper 2 原有的 2D matrix 给 usable transfer edges:`usable_scores[surplus_idx][deficit_idx]`
- 新增两个 1D 数组:`broken_pickup_scores[station_idx]` 和 `swap_scores[station_idx]`
- 三套 cache 并列,不追求统一抽象
- Phase 1 使用 first-marginal scores(预计算);Phase 2 使用 dynamic m-th marginal scores(逐步更新)

**确认:** [x] 确认 v1 设计(CC 可在实现时调整具体数据结构)

---

### B6. Bivariate surplus / deficit 定义

**设计:**
- `Usable surplus = max(0, p_i - target_i)`
- `Usable deficit = max(0, target_i - p_i)`
- Broken 作为独立 attribute(`b_i > 0` 即有 broken bike),不纳入 surplus/deficit 定义
- Station 分类:usable-surplus / usable-deficit / usable-balanced,与 broken 状态正交
- 一个 station 可以同时是 usable-surplus **且** 有 broken bike(例如 `p=25, target=20, b=8`)

- [x] 确认 v1 设计

---

### B7. Repairer 在 clustering MILP 中的处理

**设计:post-hoc proportional allocation**
- Clustering MILP **不显式建模 repairer routing 或 repairer 数量约束**
- Clustering MILP 的目标函数 **包含 swap 操作的 EUDF 收益**,假设 repair 能力充足
- Clustering 结束后,按各 cluster 的 broken bike 总量比例,把全局 repairer 分配到各 cluster
- 每 cluster 的 HGSADC-SBC 用分到的 repairer 数量做实际 routing

**已知 gap:** 详见 C3。

- [x] 确认 v1 设计

---

### B8. Polyhedral EUDF 系数的性质

**需 W1 确认:** 读 Paper 1 Appendix A + `linear_diss_i.txt` 生成脚本,确认系数是:
- [ ] 凸包的 supporting hyperplanes(可直接用于 MILP linearization)
- [ ] 局部切平面(需退回 grid-based SOS2 分段线性化)

**v1 假设:** 先假设是凸包 supporting hyperplanes(Paper 1 使用方式暗示如此)。W1 确认后若不是,退回 grid-based。

- [x] 同意 v1 假设 + 退路方案(W1 确认后更新)

---

### B9. CO₂ 在 clustering 阶段的处理

**设计:**
- **Clustering 阶段(E-ATS + MILP)只优化 EUDF,不考虑 CO₂**
- CO₂ 只在 Stage B 的 HGSADC-SBC routing 阶段,通过 Paper 1 的 weighted objective(EUDF + CO₂)进入
- 实验结果表格报告 CO₂(作为 reporting metric),但不作为 clustering 决策的优化目标

**设计动机:**
- Paper 2 的 clustering 也不考虑 CO₂,保持一致
- CO₂ 主要由 routing 决策(行驶距离)决定,clustering 阶段无法准确预估
- 把 CO₂ 引入 clustering MILP 会增加模型复杂度,v1 不做

- [x] 确认 v1 设计

---

## Part C:已知 Limitations

> v1 设计立场带来的简化。Paper 3 不尝试解决这些问题,诚实标注为 known limitations + future work。W3-W4 实验可定量报告其中部分的严重程度。

### C1. Clustering 的"单次访问"假设与 Paper 1 原问题不一致

**Gap 描述:**
- Paper 1 原问题允许 truck 多次回 depot、多次访问任何 station、多辆 truck 独立 routing
- Clustering 阶段 E-ATS 假设每站单次物理访问,MSS 也基于此
- Gap 由 Stage B 的 HGSADC-SBC 吸收(routing 在完整自由度下重新决策)

**定量报告(W3-W4 实验):**
- 对比 E-ATS activated stations 与 HGSADC-SBC 实际 routed stations 的重合度
- 报告平均重合率和差异分布

**Future work:** 允许 clustering 阶段显式建模"重点 station 多次访问"的 proxy。

---

### C2. Truck 时间和 repairer 时间独立假设

**Gap 描述:**
- Clustering 阶段把 truck 时间预算和 repairer 时间预算分开核算,隐式假设两支队伍并行工作
- 实际 routing 中两支队伍可能有时序依赖(例如 repairer 先修好才能被 truck 取走)
- Stage B 的 HGSADC-SBC 捕获联合调度,但 clustering 阶段看不到

**Future work:** Joint time budget modeling in clustering。

---

### C3. Repairer 的 post-hoc proportional allocation

**Gap 描述:**
1. Clustering MILP 假设 repair 能力充足,可能高估 swap 操作的 EUDF 收益
2. Proportional allocation 忽略"高需求站 repair 边际价值 > 低需求站"这一事实
3. 两个 fleet 的联合 clustering 是真正的 open problem

**定量报告(W3-W4 实验):**
- 设计一组 instance:broken bike 分布与 station 需求强度反相关
- 对比 v1 vs Paper 1 holistic 在这组 instance 上的性能差距

**Future work:** 双 fleet 的 joint clustering。

---

### C4. Clustering time proxy 与真实 routing time 的 gap

**Gap 描述:**
- MSS + depot penalty 是 principled heuristic proxy,不是严格上界
- MSS 假设 depot-centric star 拓扑(真实 routing 可能是不同拓扑)
- Depot penalty 基于容量下限估计(真实 routing 的 depot 访问模式可能不同)
- 某些 cluster 可能被 proxy 判为 feasible 但 Stage B 发现不可行,反之亦然

**定量报告(W3-W4 实验):**
- 记录每 cluster 的 proxy 估计时间 vs HGSADC-SBC 实际时间
- 报告平均 gap、worst-case gap、infeasibility 发生率

**Dissertation 中的措辞方向:**

> The clustering phase uses an MSS-based time proxy extended with a capacity-aware depot penalty. This proxy intentionally abstracts away the full routing flexibility of the underlying problem to keep the clustering MILP tractable. The exact routing feasibility is enforced at Stage B by the HGSADC-SBC solver, which operates under the full problem formulation. This two-stage separation of concerns—heuristic feasibility estimation in clustering, exact routing in solving—is standard in the CFRS literature (Fisher & Jaikumar 1982, Forma et al. 2015, Schuijbroek et al. 2017).

**Future work:** Tighter proxy 或 adaptive budget adjustment。

---

### C5. E-ATS Phase 2 lazy re-evaluation 在 mixed transfer types 下的正确性

**Gap 描述:**
- Paper 2 ATS Phase 2 用 lazy re-evaluation 避免每次 accept 后全量重算
- Mixed transfer types 下,一个 swap 操作同时改变 station 的 `(p, b)`,影响后续所有涉及该站的三类 edge 分数
- Lazy re-evaluation 可能导致过时分数被使用

**v1 处理:**
- 先按 lazy re-evaluation 实现
- W2 prototype 用 broken bike = 0 的退化 instance 做回归测试(应与 Paper 2 ATS 结果一致)
- 若退化测试通过,lazy 可接受
- 若不通过,改为 eager re-evaluation

---

### C6. E-ATS 未显式追踪 truck capacity 在 usable transfer 和 broken pickup 间的共享

**Gap 描述:**
- Usable transfer(装载/卸载 usable bikes)和 broken pickup(装载 broken bikes)共享 truck 的物理容量
- E-ATS Phase 1 允许同一 station 同时被 usable transfer 和 broken pickup 选中(B4 的 per-type mutual exclusivity),但不检查两者合计是否超出 truck capacity
- Paper 2 的 ATS 也不显式追踪 capacity(这是 CFRS 文献的常见做法——capacity 在 routing 阶段 enforce)
- 这可能导致 E-ATS 过度乐观地 activate 操作,后被 Stage B 的 routing solver 截断

**v1 处理:** 不追踪,与 Paper 2 保持一致。Stage B 负责 enforce capacity。

**Future work:** 在 E-ATS 中引入轻量 capacity tracking。

---

### C7. CO₂ 未纳入 clustering 阶段优化

**Gap 描述:**
- CO₂ 排放主要由 routing 决策(行驶距离、depot 返程次数)决定
- Clustering 阶段只优化 EUDF,不考虑 CO₂
- 不同 clustering 方案可能产生不同的总行驶距离,间接影响 CO₂,但 clustering 阶段无法准确预估
- CO₂ 只在 Stage B 的 HGSADC-SBC routing 中通过 weighted objective 进入

**v1 处理:** CO₂ 作为实验报告指标,不作为 clustering 优化目标。与 Paper 2 一致。

**Future work:** 在 clustering MILP 中引入 travel-distance proxy 作为 CO₂ 的间接优化目标。

---

## Part D:需要 W1 实验验证的问题

> 这些问题留给 W1 的验证实验来回答。这里只记录需要验证的项。

### D1. (对应 CC Q10) HGSADC-SBC 在小 cluster(10-40 站)上的稳定性

**验证方法:**
- 从 NYC Citi Bike 中抽取 20 个不同的 40 站随机子集
- 每个子集:1 truck + 按比例分配的 repairer + 10% broken bike
- 跑 HGSADC-SBC,记录:solve time, objective value, 是否收敛
- **通过标准:** 20 秒内出解,20 次 objective std < 5%

**状态:** 🟥 未开始

**结果记录(完成后填):** ________

---

### D2. (对应 CC Q13) HGSADC-SBC 的 depot 处理在 cluster 上下文下是否正确?

**验证方法:**
- 在 D1 的 setup 中,检查 HGSADC-SBC 的输入 travel matrix 是否正确包含 depot
- 检查输出 route 是否从 depot 出发、回到 depot

**状态:** 🟥 未开始

**结果记录(完成后填):** ________

---

### D3. E-ATS v1 实现在 broken = 0 退化下是否匹配 Paper 2 ATS?

**验证方法:**
- W2 实现 E-ATS 后,在 Paper 2 的原 50 站 instance(broken = 0)上跑
- 结果应与 Paper 2 ATS 在同 instance 上的结果完全一致(或数值等价)

**状态:** 🟥 未开始

---

### D4. (对应 B8) Polyhedral EUDF 系数的性质确认

**验证方法:**
- 读 Paper 1 Appendix A + `linear_diss_i.txt` 的生成脚本
- 确认系数是凸包 supporting hyperplanes 还是局部切平面

**状态:** 🟥 未开始

**结果记录(完成后填):** ________

---
## Part E:留给 CC 自己决定的纯工程问题

> 涉及 CC Q7(dissimilarity matrix 设计)和 Q18(EUDF 预计算 pipeline 位置)。这些本质是实现细节,CC 基于 codebase 熟悉程度直接决定,在第二轮输出里说明选择和理由即可。

---
