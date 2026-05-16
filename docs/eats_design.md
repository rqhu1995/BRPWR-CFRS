# E-ATS 设计稿

**Date:** 2026-04-22  
**Status:** 设计冻结,进入 W2 Tier A 实现。
**Predecessor:** Paper 2 `ats.*`(保留,供 D3 regression 使用)。
**对齐 benchmark:** `BRPWR-Gurobi/model/` 的 MILP 是此问题的 canonical 定义,任何 E-ATS 假设与 MILP 冲突时以 MILP 为准。

---

## 1. 目标与范围

E-ATS(Extended Activated Transfer Selection)是 Paper 3 HGS-EUC 的 cluster 评估核心。
它扩展 Paper 2 的 ATS,把原本只处理 `usable transfer` 一类的流动,扩成**三类并存**的 transfer 选择:

| 类型 | 含义 | 操作主体 |
|---|---|---|
| `kUsable` | 从 surplus station 搬 1 辆 usable bike 到 deficit station | truck |
| `kBrokenPickup` | 从某 station 拉走 1 辆 broken bike 到 depot | truck |
| `kRepair` | 在某 station 把 1 辆 broken 修成 usable(`b -= 1, p += 1`) | repairer |

E-ATS **是 Stage A 的 approximation**。它**不**精确模拟 routing、不 enforce truck capacity、不建 multi-trip。这些留给 Stage B(HGSADC-SBC)。

---

## 2. 与 MILP 真相的对齐与简化

| 项 | MILP 真相 | E-ATS 采用 | Gap 处理 |
|---|---|---|---|
| Truck tour 结构 | 可多次进出 depot(约束 30 flow conservation `i ∈ S0`) | **单趟 tour** 的 MSS upper bound | Stage B 会找真实 tour |
| Truck capacity | `psiu + psib ≤ truck_cap` 在任意 arc | **不 enforce** | Stage B 处理 |
| Broken bike 卸车 | `yb-` 在任一回 depot 时发生,每次 `t_load` | **并入 `2 × q × t_load`**(装 + 卸均一次) | 同 MILP |
| Repairer 速度 | `trip_time_man = ceil(trip_time × 1.68)` | `1.68 × trip_time`(不 ceil) | ceil 是 time-indexed 离散化需要,连续公式下可忽略 |
| Usable 卸车 | `yu-` 在 deficit station | 并入 `2 × q × t_load` | 同 MILP |
| 维修动作 | `t_repair × g[i,t,m]` 端到端 | `q × t_repair` | 同 MILP |
| 目标函数 | `2·F + 0.06·e + 1e-8·time` | E-ATS 只算 `F`(EUDF 部分),`e` 和 `time` 留 Stage B | 同 Paper 2 ATS 的 scope |

**Known limitations**(Paper 3 Part 4 U5 / C4):
- 当 cluster 内 `V_broken` 超过 `truck_capacity` 时,E-ATS 低估 travel 时间,会高估 cluster value。
- Repairer 分配在 Stage A 之后 post-hoc 按 broken volume 比例做(B7),E-ATS 假设每 cluster 有 1 个 repairer。

---

## 3. 数据契约:station state 扩展

### `core::Station` 新增字段

```cpp
struct Station {
    // ... 既有 univariate 字段不变 ...
    int capacity;
    int x_current;      // ≡ p_i,usable 数量
    int x_star;         // usable 的 target
    // 新增:
    int b_current;      // broken 数量
};
```

`Surplus()` / `Deficit()` 仍然只看 p。Broken 不参与 surplus/deficit 分类 —— broken 是独立的"修理需求"维度(B6)。

### `core::Transfer` 扩展

```cpp
enum class TransferType : uint8_t {
    kUsable = 0,
    kBrokenPickup = 1,
    kRepair = 2,
};

struct Transfer {
    TransferType type;
    StationId station_a;    // usable: src; broken_pickup: src; repair: station
    StationId station_b;    // usable: dst; 其余: kInvalidStationId (= -1)
    int32_t quantity;       // > 0
};

constexpr StationId kInvalidStationId = -1;
```

选择 sentinel `-1` 而非 `std::optional` 是为了保持 struct 轻量(sizeof ≤ 16 bytes,能塞进 PQ 不用堆分配)。

---

## 4. EdgeScoreCache 扩展

Paper 2 的 `EdgeScoreCache` 保留 usable 的 2D 矩阵。新增两个 1D 数组,都在 `Initialize` 时一次预计算(与 cluster 成员无关,仅依赖 station state 和 EUDF 函数)。

```cpp
class EdgeScoreCache {
    // 既有: usable 的 2D 矩阵 + 相关查询不动
    
    // 新增:
    std::vector<double> broken_pickup_scores_;   // 按 station_id 索引,全网 1D
    std::vector<double> repair_scores_;          // 按 station_id 索引,全网 1D
    
    // 新增查询 API(按 cluster station 集合过滤 + 排序):
    std::vector<BrokenCandidate> GetBrokenPickupCandidates(
        const std::vector<int>& cluster_station_ids) const;
    std::vector<RepairCandidate> GetRepairCandidates(
        const std::vector<int>& cluster_station_ids) const;
};
```

### First-marginal score 公式(所有 score 单位:EUDF drop per second)

```
usable_score(i, j)       = [F(i, p_i, b_i)   − F(i, p_i-1, b_i)
                          + F(j, p_j, b_j)   − F(j, p_j+1, b_j)]  / (2 × t_load)

broken_pickup_score(i)   = [F(i, p_i, b_i)   − F(i, p_i,   b_i-1)] / (2 × t_load)

repair_score(i)          = [F(i, p_i, b_i)   − F(i, p_i+1, b_i-1)] / t_repair
```

Usable 和 broken pickup 分母都是 `2 × t_load`(装 + 卸两次 loading),repair 只 `t_repair`(单端动作)。

这三个公式只依赖 `(p, b)` 当前值,不依赖 cluster —— 所以都可预计算。

---

## 5. ClusterTimeTracker

E-ATS 内部状态机,增量维护两路并行工作流的时间:

### 状态

```
truck 路:
    truck_mss_star          (非 depot active 节点间 star diameter)
    truck_depot_bounds      (最远 active 到 depot 的单程)
    truck_load_accum        (Σ_usable 2 q t_load + Σ_broken 2 q t_load)
    truck_active_set        (usable 两端 ∪ broken pickup 源)

repair 路:
    repair_mss_star
    repair_depot_bounds
    repair_action_accum     (Σ_repair q × t_repair)
    repair_active_set       (repair 目标站)
```

### 合成

```
truck_wall  = truck_mss_star + 2 × truck_depot_bounds + truck_load_accum
repair_wall = 1.68 × (repair_mss_star + 2 × repair_depot_bounds) + repair_action_accum
cluster_time = max(truck_wall, repair_wall)
feasibility: cluster_time ≤ time_budget
```

### 增量更新(每个 TryAccept)

| 接受的 transfer type | 更新 |
|---|---|
| `kUsable(i, j, q)` | `truck_active_set ∪= {i, j}` → 更新 truck_mss_star, truck_depot_bounds;`truck_load_accum += 2 q t_load` |
| `kBrokenPickup(i, q)` | `truck_active_set ∪= {i}` → 更新 truck_mss;`truck_load_accum += 2 q t_load` |
| `kRepair(i, q)` | `repair_active_set ∪= {i}` → 更新 repair_mss;`repair_action_accum += q × t_repair` |

使用 Paper 2 `UpdateMaxSpanningStarIncremental` + `UpdateDepotBoundsIncremental`(现有代码),两路独立调。

---

## 6. Phase 1: 合并 PQ + per-station 状态机

### 数据结构

```cpp
struct PhaseOneEntry {
    TransferType type;
    int station_a;      // usable: src; broken: src; repair: station
    int station_b;      // usable: dst; 其余: kInvalid
    double score;       // 插入时分数
    int capacity;       // 插入时可行 quantity 上限
};

priority_queue<PhaseOneEntry>  // 按 score 降序
```

三类候选(从 EdgeScoreCache 拉出)一起入堆,按 `ΔEUDF/Δtime` score 排序 —— **纯 score 顺序,不按类型分层**(拍板 d)。

### Per-station 状态

```cpp
struct StationPhaseOneState {
    enum class PFlag : uint8_t { kNone, kExport, kImport } p_flag = PFlag::kNone;
    bool usable_used   = false;    // kExport 下:已当过 src;kImport 下:已当过 dst
    bool repair_used   = false;    // kImport 下:已 repair
    bool broken_pu_used = false;   // 与 p_flag 正交
    int usable_dst_q   = 0;        // kImport 下已收的 usable 数,用于 repair_q ≤ deficit_i - usable_dst_q 约束
};
```

### 循环

```
while not pq.empty():
    e = pq.pop()
    st_a = state[e.station_a]
    
    // 按 type 检查可行性
    switch (e.type):
      kUsable(i, j):
        st_i = state[i]; st_j = state[j]
        // i 必须允许 kExport 或 kNone
        if st_i.p_flag == kImport: skip
        if st_i.usable_used: skip
        // j 必须允许 kImport 或 kNone
        if st_j.p_flag == kExport: skip
        if st_j.usable_used: skip
        // 决定 quantity
        q = min(remaining_surplus[i], remaining_deficit[j] - st_j.usable_dst_q - st_j.repair_used_q, time_feasible_q)
        if q <= 0: skip
        // 试接受
        if tracker.TryAddUsable(i, j, q) ok:
            commit; st_i.p_flag = kExport; st_i.usable_used = true
            st_j.p_flag = kImport; st_j.usable_used = true; st_j.usable_dst_q += q
      
      kBrokenPickup(i):
        if st_i.broken_pu_used: skip
        q = min(b_i, time_feasible_q)
        if q <= 0: skip
        if tracker.TryAddBrokenPickup(i, q) ok:
            commit; st_i.broken_pu_used = true
      
      kRepair(i):
        if st_i.p_flag == kExport: skip       // 禁多修
        if st_i.repair_used: skip
        // quantity 受 deficit_i 上限约束(不能修出多余 usable)
        q = min(b_i, deficit_i - st_i.usable_dst_q, time_feasible_q)
        if q <= 0: skip
        if tracker.TryAddRepair(i, q) ok:
            commit; st_i.p_flag = kImport; st_i.repair_used = true
```

### Per-station 互斥总结

| station 状态 | 可继续接受的类型 |
|---|---|
| `kNone`,broken_pu 未用 | 任意 |
| `kExport`,usable_used=true | broken pickup(如还可用) |
| `kImport`,usable_used=true, repair_used=false | repair(quantity ≤ deficit - usable_dst_q);broken pickup |
| `kImport`,usable_used=false, repair_used=true | usable dst(quantity ≤ deficit - repair_used_q);broken pickup |
| `kImport`,usable_used=true, repair_used=true | broken pickup(如还可用) |

关键约束:**kExport 下不允许 usable dst 或 repair(禁中转 + 禁多修)**;**kImport 下 usable_dst + repair 合计不超 deficit**(禁多修 usable 堆)。

---

## 7. Phase 2: 折中 lazy re-eval

### Motivation

Phase 1 只用每站每类型 1 个 slot,实际可能还有 residual:
- surplus station 还剩 usable 可送
- deficit station 还缺 usable
- broken station 还剩 broken 没取走
- 已 repair 过的 station 还有 broken 可再修

Phase 2 在 Phase 1 的基础 state 上,用 m-th marginal 做 residual flow matching。

### Lazy 策略(折中方案,拍板 i)

- **基础模式**:沿用 Paper 2 的 "10% tolerance + pop-时重算" lazy PQ。
- **例外**:每次 `accept(kRepair, i, q)`,**主动把所有 station i 相关的 `kBrokenPickup` 条目从 PQ 里 invalidate**(因为 repair 改了 `b_i`,该站 broken pickup 的 first-marginal 从 `F(p,b) - F(p,b-1)` 变成 `F(p',b') - F(p',b'-1)`,其中 `p' = p + repair_q, b' = b - repair_q`,变化太大 10% tolerance 覆盖不住)。

Invalidate 的实现不需要 O(log n) 删除 —— 用 per-station `broken_pickup_version[i]` 计数器,PQ 条目带 `version` 标签,pop 时对比,版本过期的直接丢。每次 repair 触发 `broken_pickup_version[i]++`,并把基于新 b_i 的新 broken pickup 条目重插 PQ。

### Phase 2 per-station 互斥放松

Phase 2 不再受 `usable_used` / `repair_used` 的 1-slot 限制(同站可再来);但 p-flag **仍然锁定**(kExport 的 station 仍然不能 repair 或收 usable,即 "禁多修"、"禁中转" 原则在 Phase 2 仍生效)。

---

## 8. 顶层接口

```cpp
std::pair<std::vector<core::Transfer>, double>
eats::SelectActivatedTransfers(
    const core::Cluster& cluster,
    std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    const Parameters& params,
    const std::function<double(int, int, int)>& udf_at,   // F(station_id, p, b)
    const EdgeScoreCache& edge_cache);
```

- 返回 `(transfers, cluster_time)`(非 Paper 2 的 travel_time_upper_bound,改为完整 cluster_time,见 §5)。
- `udf_at` 升到 3-arg(bivariate),第三个参数是 `b`。
- `params` 需要新字段:`t_repair`(秒),`repairer_time_multiplier`(默认 1.68)。

### `Parameters` 新增字段

```cpp
class Parameters {
    // 既有...
    // 新增:
    double t_repair_ = 300.0;                    // 默认 300 s,对齐 MILP default
    double repairer_time_multiplier_ = 1.68;     // 对齐 MILP dataloader.py:47
};
```

### `single_pass_mode` 的 E-ATS 对应

沿用 Paper 2 的 `ats_single_pass_mode` flag(拍板 k),E-ATS 跳过 Phase 2,Phase 1 一趟直出。默认关,用户显式 set 才开。

---

## 9. 切换点

`hgs_euc/src/problem/bike_clustering_problem.cpp` 的 `EvaluateCluster`:
- 现在调 `ats::SelectActivatedTransfersWithCache(...)`
- 改调 `eats::SelectActivatedTransfers(...)`
- `ats.*` 文件保留不动,D3 regression(W2 Tier D)会用它做对比 baseline。

---

## 10. D3 regression(W2 Tier D 验证)

- Instance:Paper 2 原 50 站 instance
- 强制:所有 station `b = 0`
- 对比:`ats.SelectActivatedTransfersWithCache(...)` vs `eats.SelectActivatedTransfers(...)`(退化场景)
- 通过标准:activated transfer 集合一致(或数值等价),cluster objective 差异 < 0.1 %
- 失败 → Phase 2 改全 eager(慢但显然正确,回退 C5)

---

## 11. 实现顺序(W2 Tier A 内部)

1. `core/transfer.hpp` — 加 `TransferType` enum,扩展 `Transfer` struct,加 `kInvalidStationId`
2. `core/station.hpp` — 加 `b_current`,`BrokenCount()`
3. `evaluation/edge_score_cache.hpp/cpp` — 加两个 1D 数组 + Initialize + 查询 API
4. `evaluation/eats.hpp` — 顶层签名
5. `evaluation/eats.cpp` — Phase 1/2 + ClusterTimeTracker
6. `problem/bike_clustering_problem.cpp` — 切换到 E-ATS
7. `cmake build` — 验证编译
8. Smoke test — 用已有 instance 跑一遍确认不 crash

不在 Tier A:
- EUDF loader Python 端(Tier B)
- Glue layer(Tier B)
- D3 regression 实验(Tier D)

---

## 12. 小拍板索引(供溯源)

| 拍板点 | 决议 | 出处 |
|---|---|---|
| a | EUDF 函数 bivariate,不拆 | 2026-04-22 对话 |
| b | swap → repair 的 Δ 公式 `F(p,b) − F(p+1, b−1)` | 同上 |
| c | broken pickup Δ 公式 `F(p,b) − F(p, b−1)` | 同上 |
| d | Phase 1 纯 PQ score 顺序 | 同上 |
| e | per-station p-flag + broken 正交;禁中转 + 禁多修 | 同上(严苛版) |
| f | Phase 1 允许 quantity > 1 | 同上 |
| g | broken pickup 进 truck MSS;repair 进 repair MSS | 同上 |
| h | truck 和 repair 时间取 max(并行工作) | 同上 |
| i | Phase 2 折中:10% tolerance + accept-repair invalidate broken_pickup 条目 | 同上 |
| j | `Transfer.station_b = -1` sentinel | 同上 |
| k | 保留 `single_pass_mode`,默认关 | 同上 |
| PS | Stage A 不建模 multi-trip depot + truck capacity | 同上(confirm approximation 范围) |
| Q1 | `REPAIRER_SPEED_FACTOR` → `REPAIRER_TIME_MULTIPLIER` 改名 | 同上 |
| Q2 | broken pickup 时间 `2 × q × t_load`(对称 usable) | 同上 |
| Q3 | 术语 swap → repair;`t_repair` 端到端,无 loading | 同上 |
