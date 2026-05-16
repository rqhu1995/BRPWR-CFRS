# Raw 数据 schema 清单(Tier B-0 前的 snapshot)

**Date:** 2026-04-23  
**Purpose:** B0-A 产出,为 B0-B(HDF5 schema 设计)提供完整 superset。
**Sample source:**
- Paper 1 / Paper 3 MILP: `BRPWR-HGSADC-SBC/Instances/6_1/` ≡ `BRPWR-Gurobi/resources/datasets/6_1/`(两仓各保留一份相同 benchmark)
- Paper 2 CFRS: `BRP-Cluster/data/canonical/n10/`

---

## 1. Paper 1 / Paper 3 MILP 格式(每 instance 一个目录)

目录命名 `{N}_{I}` (N = 站数,I = 实例序号)。6 站 1 号实例下共 **4N + 2 = 26 个 `.txt`**。

### 1.1 `station_info_{N}.txt`

| 属性 | 值 |
|---|---|
| 分隔符 | **Tab** |
| Header | 有:`station_id\tcapacity\tcurUsable\ttargetUsable\tcurBroken` |
| 行数(除 header) | N(不含 depot) |
| Depot 坐标 | **不在文件里**(通过 time_matrix 的第 0 行 / 列编码) |
| Dtype | 全 int |

**示例(6_1)**:
```
station_id  capacity  curUsable  targetUsable  curBroken
382         23        7          15            1
389         27        14         11            5
...
```

- `station_id` 是**原始 dataset ID**,上层 C++ / Python loader 会 re-index 成 1..N 作为内部索引。
- 不含 `Station Name`、`Latitude`、`Longitude`。

### 1.2 `time_matrix_{N}.txt`

| 属性 | 值 |
|---|---|
| 分隔符 | **Tab** |
| Header | 无 |
| 维度 | `(N+1) × (N+1)`,index 0 = depot |
| Dtype | float |
| **单位** | **秒** |
| 对称性 | 允许非对称 `time[i,j] ≠ time[j,i]` |

### 1.3 `dissat_table_{i}.txt`(i = 1..N,每站一个)

| 属性 | 值 |
|---|---|
| 分隔符 | **Space** |
| Header | 无 |
| 维度 | `(C_i + 1) × (C_i + 1)` |
| 行索引 p | 0..C_i(usable bikes) |
| 列索引 b | 0..C_i(broken bikes) |
| Dtype | float |
| 约定 | `p + b > C_i` 的 cell = `0.0`(哨兵,语义上 infeasible,**不是**真实 EUDF = 0) |

**示例(站 1,C=23 → 24×24)** 来自 `6_1`:
- `dissat_table_1.txt[0][0] = 15.514397`(完全空,用户全在等 → 最不满意)
- `dissat_table_1.txt[15][1]` 是 `F(p=15, b=1)`
- `dissat_table_1.txt[20][10] = 0.000000`(p+b=30 > C=23,sentinel)

### 1.4 `BCRF_{i}.txt`(truck BCRF)和 `BCRFR_{i}.txt`(repairer BCRF)

| 属性 | 值 |
|---|---|
| 分隔符 | **Space** |
| Header | 无 |
| 维度 | `(C_i + 1) × (C_i + 1)` |
| Dtype | float |
| 约定 | 同 dissat_table,`p + b > C_i` 的 cell = 0.0 |

**文件名更正**:实际是 `BCRF_<i>.txt`(truck),**不是** README 里写的 `BCRFT_<i>.txt`。

### 1.5 `linear_diss_{i}.txt`

| 属性 | 值 |
|---|---|
| 分隔符 | **Comma** |
| Header | 无 |
| 行数 | `(C_i + 1)(C_i + 2) / 2`(仅 feasible `p + b ≤ C_i` 的 (p,b) 组合) |
| 列 | `p, b, α, β, γ, s`(6 列) |
| Dtype | int, int, float, float, float, float |
| 含义 | `α·p + β·b + γ ≤ F(p, b)`,s 是该 hyperplane 的 deviation / slack |

**站 1(C=23,6_1)** 有 24·25/2 = **300** 行,文件 `wc -l` 确认一致。

---

## 2. Paper 2 CFRS 格式(每 instance 一个目录)

目录命名 `n{N}`(N = 站数)。每目录 **2 个 `.csv`**。

### 2.1 `station_data.csv`

| 属性 | 值 |
|---|---|
| 分隔符 | **Comma** |
| Header | 有 |
| 行数(除 header) | N(不含 depot) |
| 列数 | `8 + (C_max + 1)` = 8 + UDF 列(n10 共 132 列 → `C_max = 123`) |

**列定义**:
| 列名 | Dtype | 说明 |
|---|---|---|
| `Station ID` | str(hash-like) | 原始 dataset ID |
| `Station Name` | str | 人读 label |
| `Latitude` | float | |
| `Longitude` | float | |
| `Capacity` | int | C_i |
| `Current Inventory` | int | 初始 usable 数 |
| `Optimal Inventory` | int | target usable 数 |
| `Min UDF` | float | 该站 UDF 最小值(参考) |
| `UDF(0) ... UDF(C_max)` | float | **univariate** F(p),只填 `p ≤ C_i` 范围;`p > C_i` 为空 |

**无** `curBroken` 列(Paper 2 假设 b = 0)。

### 2.2 `duration_matrix.csv`

| 属性 | 值 |
|---|---|
| 分隔符 | **Comma** |
| Header | 有(第一行 + 第一列均为 label) |
| 第 1 列 | `From/To`,值是 `depot` / `<station_id_hash>` |
| 第 1 行 | header,同上 |
| 数值区域 | `(N+1) × (N+1)`,index 0 = depot |
| Dtype | float |
| **单位** | **分钟**(Paper 2 默认,和 Paper 1/3 秒冲突) |
| 对称性 | 允许非对称 |

---

## 3. 两家数据的 superset(HDF5 schema 要 cover)

| 字段 | Paper 1/3 | Paper 2 | HDF5 里怎么存 |
|---|---|---|---|
| `station_id`(原始) | int(`382` 等) | str(hash) | 统一成 string 变长字段 |
| `capacity` (`C_i`) | ✅ int | ✅ int | int |
| `current_usable` (`p_i^0`) | ✅ int | ✅ int | int |
| `target_usable` (`p_i*`) | ✅ int | ✅ int | int |
| `current_broken` (`b_i^0`) | ✅ int | ❌(=0) | int,Paper 2 默认 0 |
| `latitude` / `longitude` | ❌ | ✅ float | float,Paper 1/3 填 `NaN` |
| `station_name` | ❌ | ✅ str | string,Paper 1/3 填 `""` |
| `time_matrix` | ✅ 秒 | ✅ **分钟 → 转秒** | float,attribute 记 `units=s` |
| `dissat_table` F(p,b) | ✅ per-station 二维 | ⚠️ 只有 univariate F(p) | **3D array `[N, C_max+1, C_max+1]`**;Paper 2 实例:`F(p, 0) = 原 UDF(p)`,`F(p, b>0)` 填 `NaN`(或 0 sentinel)|
| `bcrf_truck` | ✅ | ❌ | 3D array,Paper 2 填 `NaN` |
| `bcrf_repair` | ✅ | ❌ | 3D array,Paper 2 填 `NaN` |
| `linear_diss` | ✅ 稀疏 (p,b,α,β,γ,s) | ❌ | 2D compound `[K, 6]`,Paper 2 为空 dataset 或不存 |

---

## 4. 关键 quirks 要记住

1. **Sentinel 0.0 vs 真实 0** — Paper 1/3 的 dissat_table/BCRF 里 `p + b > C_i` cell = `0.0` 是 sentinel,不是真实值。HDF5 里应该**改成 NaN**,消除歧义(真实 UDF 确实可能接近 0 但永远严格 > 0)。
2. **Paper 2 的 UDF 升维** — Paper 2 实例一旦进 HDF5,F(p, b=0) 直接拷自原 `UDF(p)`,F(p, b>0) 填 NaN。这样 Paper 2 instance 仍然能被"bivariate 读 API"识别,只是 `b > 0` 的查询返回 NaN(或调用方检测到 NaN 就退化成 univariate)。
3. **`linear_diss` 行数公式** — `(C_i + 1)(C_i + 2) / 2`,对 C=23 算出 300,和文件行数一致。
4. **Paper 2 的 `Station Name`** — 存 HDF5 时保留(人读 inspect 方便),但算法不用。
5. **时间单位** — Paper 2 数值转秒时要**全矩阵 × 60**,包括 config 里的 `load_time`、`time_budget` 等派生量。
6. **Depot 在 matrix 的位置** — 两家都是 index 0,无冲突。

---

## 5. 下一步

B0-B 产出 `hdf5_schema.md`,基于本文档的 superset 表格设计 groups / datasets / attributes。
