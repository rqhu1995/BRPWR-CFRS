# Paper 3 v1 工作计划

- **会议日期**：2026-04-26 supervisor zoom（Paper 3 v1 方向定稿）
- **计划生效日**：2026-04-27
- **目标交付日**：2026-06-30 完成可交 supervisor 审阅的 paper manuscript

## 1. v1 范围与边界

**做**：
- Cluster 大小 100（supervisor 确认）
- 三方法 × 三档网络大小完整对比
- 目标函数无 CO₂ 项（emission coefficient = 0.06 一并去掉）
- 多 seed 科学实验（沿用 Paper 1 默认 20 algo seeds × 多 instance seeds）

**不做（v2 范畴，盯着投好期刊时再做）**：
- Cluster 阶段考虑两类车型（truck + e-tricycle）的最优分配
- 多 agent 协同分配优化
- 用 Single-solution 启发式（LNS）替换 HGS 改善 init 速度
- **不直接编辑毕业论文文件**——先把 Paper 3 写成独立 manuscript，dissertation 拼接是下一步独立任务

## 2. 三方法对比矩阵

| Method | 算法 | Fleet 配置 |
|---|---|---|
| **A. Gurobi 全问题** | 时间索引 MILP | K=⌈N/100⌉ trucks + K repairers（与 Paper 3 一致） |
| **B. HGSADC-SBC 全问题（无 clustering）** | Paper 1 算法 | K=⌈N/100⌉ trucks + K repairers |
| **C. CFRS + per-cluster HGSADC-SBC（Paper 3 proposed）** | Paper 2 clustering + Paper 1 routing | 每 cluster 1 truck + 1 repairer |

Gurobi 设置（Paper 1 一致）：4 threads, Heuristics=0, 2h time limit, trivial MIPStart。
HGS 参数（Paper 1 Table 5.2）：mu=25, λ=40, itEDU=40, nbIterNoImp=5000, gaTimeLimit=7200s。

## 3. 网络大小三档与实例策略

| 档位 | N | Gurobi 策略 | 实例来源 |
|---|---|---|---|
| 小 | 60, 90, 120, 150 | 跑到 feasible / optimal | **待新建**，每档 ≥5 实例 |
| 中 | 200, 300, 500 | 喂烂解（trivial MIPStart）让 Gurobi 跑 bound | Paper 1 现成 Citi Bike 2017 instances |
| 大 | 800, 1000, 2000 | **不跑 Gurobi**（MILP build 即 OOM，连 lower bound 也无） | Paper 2 instance + paper3/dissat 新算 EUDF |

## 4. <1% Gurobi gap 原则（小规模档位的硬性要求）

**达标定义**：在某 instance 上 Method C obj ≤ Gurobi UB（即同等或更好），或差距 <1%。

**策略**：
- 默认每档（60/90/120/150）生成 5 个 instance seeds，全跑完 Method C vs Gurobi。
- 若某些超过 1%、某些低于 1%，**扩展该档到 10–20 个 seeds 里挖掘出至少 5 个达标**。
- 若普遍 5–6%（甚至 10–20%），**停下检视算法**（见第 7 节风险）。
- 乐观情况下（多数实例都达标）可把"5 个达标"目标上调到 10。

## 5. emission 项移除

| Codebase | 处理方式 |
|---|---|
| `BRP-Cluster/` (Paper 2) | 本来没有 emission，不动 |
| `BRPWR-HGSADC-SBC/` (Paper 1 metaheuristic) | 主分支保留**含** emission 版本与已发表论文一致；新建 `no-emission` branch 做去除版；动作前先检查 GitHub 远程同步 |
| `BRPWR-Gurobi/` (Paper 1 exact solver) | 同上，新建 `no-emission` branch（emission coefficient 0.06 在 `model/objective.py`） |
| `paper3/` | 直接在主代码上去除（已有 `OBJ_EMISSION_WEIGHT = 0` 设定，需审计是否完整脱钩） |

毕业论文使用的 Paper 1 baseline 数据 = `no-emission` branch 重跑出的版本。

## 6. 9 周 timeline

| 周 | 起止日期 | 任务 |
|---|---|---|
| **W1** | 4/28 – 5/4 | (1) Paper 1 两个仓库 GitHub 远程同步检查 + 创建 `no-emission` branch；(2) Paper 1 HGSADC-SBC + Gurobi 移除 emission；(3) Paper 3 codebase 移除 emission（审计）；(4) 搭小规模 instance generator（60/90/120/150 × 5）；(5) 搭 Paper 3 Gurobi runner（接 .h5 输入） |
| **W2** | 5/5 – 5/11 | (6) Paper 1 ≤500 baseline (`no-emission`) 重跑；(7) 中规模 (200/300/500) instance 配置 review；(8) 大规模 (800/1000/2000) instance 一致性 review |
| **W3-W4** | 5/12 – 5/25 | (9) 三方法 × 三档完整对比实验跑齐：A/B/C × {60,90,120,150,200,300,500,800,1000,2000} × multi-seed |
| **W5** | 5/26 – 6/1 | (10) <1% Gurobi gap 验证；(11) 不达标时算法检视/补救 — **timeline 最大风险窗口** |
| **W6-W8** | 6/2 – 6/22 | (12) 写 Paper 3 manuscript |
| **W9** | 6/23 – 6/30 | (13) supervisor review + 修订 |

## 7. 主要风险

1. **<1% Gurobi gap 一上来就普遍挂**（W5 风险）—— 若是，需在 cluster 形成阶段或下游 routing 上动算法（可能再加 1–2 周，吃掉 W6 写作时间的开头）。
2. **Paper 1 emission 重跑工作量**——≤500 站全档 baseline 重跑，wall 不短（500 站 HGS 单 seed 7113s × 20 seeds × 多 instance），W2 安排专门时段。
3. **小规模 instance 生成器**——现有 paper3 large instance 生成是为 N≥800 设计的，60/90/120/150 不一定在现成 generator 范围内，可能需要扩展或复用 Paper 1 的小实例生成逻辑。

## 8. 立即开工前的待确认 / 待查项

- [ ] `BRPWR-HGSADC-SBC` GitHub 远程主分支同步状态（确认本地未推送的修改是否已上去）
- [ ] `BRPWR-Gurobi` GitHub 远程主分支同步状态
- [ ] 这两个仓库是否各自独立 GitHub repo（确认 `no-emission` branch 在哪一个 / 哪两个上开）
- [ ] Paper 3 现有 instance generator 在小规模（60–150）是否可直接复用，还是需要扩展

完成上面 4 项 dry-run 检查后，正式进入 W1 (1)–(5) 任务。
