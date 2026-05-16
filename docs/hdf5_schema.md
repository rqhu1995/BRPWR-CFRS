# HDF5 Instance Schema v1

**Date:** 2026-04-23  
**Purpose:** B0-B 产出,定义 Tier B-0 后所有 instance 文件的统一内部结构。
**Consumers:** Paper 1 HGSADC-SBC (C++), Paper 2 CFRS HGS-EUC (C++), Paper 3 MILP (Python/Gurobi), paper3/hgs_euc (C++), `inspect_h5.py`.

---

## 0. 顶层约定

- 每 instance 一个 `.h5` 文件(示例:`6_1.h5`, `n10.h5`)。
- **时间一律秒**。所有涉及时间的数值都是秒,不接受其他单位。
- **Sentinel = `NaN`**。所有"infeasible / 不存在 / 不适用"的 cell 填 `NaN`(float64)。不再使用 0.0 作 sentinel。
- **String variable-length**(HDF5 native VLEN),Python `h5py` 默认 str,C++ `HighFive` `std::string`。
- **Chunked + gzip compression**(level 4)on 所有大 dataset(3D tables);小 dataset 可选。
- 内部 station 索引约定:**`/stations` 的 index 0..N-1 对应站 1..N**;**`/time_matrix` 的 index 0 是 depot,index 1..N 对应站 1..N**。两者差 1 的 offset 不要搞混。

---

## 1. 文件结构

```
file.h5
├── / (root, attrs only)
│   ├── @schema_version : uint8        = 1
│   ├── @units_time     : str          = "seconds"
│   ├── @source_raw     : str          = e.g. "BRPWR-HGSADC-SBC/Instances/6_1"
│   ├── @generated_at   : str (ISO8601) = "2026-04-23T11:32:00Z"
│   ├── @num_stations   : int32        = N
│   └── @capacity_max   : int32        = C_max = max_i(C_i)
│
├── /depot                    (group of scalar datasets)
│   ├── /depot/latitude       : float64 scalar   (NaN if unknown)
│   ├── /depot/longitude      : float64 scalar
│   └── /depot/name           : str scalar       = "depot"
│
├── /stations                 (group of 1D datasets, each length N)
│   ├── /stations/station_id       : VLEN str   (原始 dataset ID)
│   ├── /stations/name             : VLEN str   (human label, Paper 1 可为 "")
│   ├── /stations/latitude         : float64    (Paper 1 填 NaN)
│   ├── /stations/longitude        : float64    (Paper 1 填 NaN)
│   ├── /stations/capacity         : int32
│   ├── /stations/current_usable   : int32
│   ├── /stations/target_usable    : int32
│   └── /stations/current_broken   : int32      (Paper 2 默认 0)
│
├── /time_matrix              (2D float64, shape=[N+1, N+1])
│   ├── @units                : str = "seconds"
│   └── @asymmetric           : bool = True
│
├── /eudf                     (group)
│   │
│   ├── /eudf/dissat_table   (3D float64, shape=[N, C_max+1, C_max+1])
│   │   ├── @axis_0           : str = "station_index"
│   │   ├── @axis_1           : str = "usable_count_p"
│   │   ├── @axis_2           : str = "broken_count_b"
│   │   └── @sentinel         : str = "NaN for p+b > capacity or absent"
│   │
│   ├── /eudf/bcrf_truck     (3D float64, shape=[N, C_max+1, C_max+1])
│   │   ├── @present          : bool   — False if all NaN (Paper 2)
│   │   ├── @axis_0..2        : same as dissat_table
│   │   └── @sentinel         : str = "NaN"
│   │
│   ├── /eudf/bcrf_repair    (3D float64, shape=[N, C_max+1, C_max+1])
│   │   └── (same attrs as bcrf_truck)
│   │
│   └── /eudf/linear_diss    (group)
│       ├── @present          : bool   — False for Paper 2
│       ├── /eudf/linear_diss/0   (2D float64, shape=[K_0, 6])
│       ├── /eudf/linear_diss/1   (2D float64, shape=[K_1, 6])
│       ├── ...
│       └── /eudf/linear_diss/N-1 (2D float64, shape=[K_{N-1}, 6])
│
│           Per-station dataset attrs:
│           ├── @columns : str = "p,b,alpha,beta,gamma,slack"
│           └── @num_rows : int32 = K_i = (C_i+1)(C_i+2)/2
│
└── (no /legacy, not embedding raw txt text)
```

---

## 2. 关键决策备注

### 2.1 Padding 到 `C_max`

所有 per-station 3D table(`dissat_table` / `bcrf_truck` / `bcrf_repair`)共用同一个 `C_max` 作第 1/2 轴尺寸。Station i 只填 `[i, 0..C_i, 0..C_i]` 范围内的有效值;`[i, p, b]` 其中 `p > C_i` 或 `b > C_i` 或 `p + b > C_i` 一律 **NaN**。

**理由**:rectangular 3D array C++/NumPy 读入一步到位,不需要 per-station 变长逻辑。空间开销:`C_max ≤ 50` 的 instance,表大小 ~N × 48² × 8 B ≈ 18 KB/表/station,gzip 压缩后更小。对 n2000(C_max=123)也只有 8 MB/表 总量,可接受。

### 2.2 `bcrf_truck` / `bcrf_repair` / `linear_diss` 的 `@present` attribute

Paper 2 的 instance 没有 BCRF 和 linear_diss,但 schema 仍然保留这些 dataset/group(可能整个都是 NaN,或者 linear_diss 是 empty group)。加 `@present` bool attribute 显式区分"数据缺失"和"数据全 NaN 是正常的"。

**Loader 使用**:
- C++ 读之前先看 `@present`,False 就跳过该 table,不试图解释 NaN 为算法输入。
- `inspect_h5.py --ls` 打印时明确标注 "(not present)"。

### 2.3 `/stations` vs `/depot` 分开

原本可以把 depot 作为 `/stations` 的 index 0。拆开的理由:

- depot 没有 `capacity` / `current_usable` / `current_broken` 等语义 —— 塞进同一集合要填哨兵,容易引起 loader 误读
- depot 只有坐标和 name,字段少,独立小 group 更合适
- `time_matrix` 约定 index 0 = depot,与 `/stations` 的 index 0 = station 1 错位一格 —— 拆开后这个错位在 API 里更难搞混

### 2.3.1 `/stations` 为什么是 group 而非 compound 1D dataset

原先设计成 compound dataset(一个 struct 数组),人读方便但 C++ 读麻烦:HighFive 读 compound 需要 `HIGHFIVE_REGISTER_TYPE` 注册 + 匹配 struct,字段增减都要同步改 C++ struct。

改成 group + per-field 1D arrays 后:
- C++ 读 `stations/capacity` 成 `std::vector<int>`,一行代码
- Python 读 `f["stations/capacity"][:]` 也是一行
- `inspect_h5 --table stations` 依然能拼成 DataFrame(见 `cmd_table`)
- 字段增减只影响 builder 和相应 consumer,不影响其他人

### 2.4 为什么不加 `station_id → index` lookup dataset?

Loader 读 `/stations` 时可以 O(N) 扫出 `station_id → index` map,不需要额外 dataset。对 N ≤ 2000 的规模,这个扫开销可忽略。保持 schema 简洁。

### 2.5 Version bumping 策略

`@schema_version` 从 1 开始。未来改动的约定:

- **新增 dataset / attribute**:version 不 bump,老 loader 遇到未知 key 忽略即可。
- **修改 dtype / shape / 语义**:version bump。Loader 启动时 assert version,不匹配立刻 fail,不做自动 migration。
- **删除 dataset**:version bump,老 loader 立刻 fail。

---

## 3. 文件命名约定

| 源 | 文件名 | 示例 |
|---|---|---|
| Paper 1 / Paper 3 MILP (`{N}_{I}` 目录) | `{N}_{I}.h5` | `6_1.h5`, `200_1.h5` |
| Paper 2 (`n{N}` 目录) | `n{N}.h5` | `n10.h5`, `n200.h5` |

两仓各自保留自己习惯的文件名前缀(n 或纯数字),不强行统一。Loader 由 config path 指定具体文件。

---

## 4. 推荐 chunking + compression

| Dataset | Chunks | Compression |
|---|---|---|
| `/time_matrix` | `auto` | gzip-4 |
| `/eudf/dissat_table` | `(1, C_max+1, C_max+1)` (逐站) | gzip-4 |
| `/eudf/bcrf_truck` / `bcrf_repair` | `(1, C_max+1, C_max+1)` | gzip-4 |
| `/eudf/linear_diss/<i>` | `auto` | gzip-4 |
| `/stations` | `auto` | none(通常很小) |
| `/depot` | none | none |

**Rationale**:per-station 3D table 按 station 切块,这样读单站(`inspect --station 42`)只解压一片,热路径也是 per-cluster 按少数几个 station 读。

---

## 5. `inspect_h5.py` subcommands 约定

| Subcommand | 输出 |
|---|---|
| `inspect_h5 a.h5 --ls` | tree view 列出所有 group / dataset + shape + dtype + `@present` |
| `inspect_h5 a.h5 --station <id>` | 打印该站的 `/stations` row + `dissat_table[i]` + `bcrf_truck[i]` + `bcrf_repair[i]` 的 DataFrame-形 table |
| `inspect_h5 a.h5 --table <name>` | 打印整个 dataset(time_matrix / dissat_table / bcrf_* 等) |
| `inspect_h5 a.h5 --diff b.h5` | 逐 dataset diff:对齐后 subtract,列出 `abs_max_delta > 1e-9` 的 dataset |

`<id>` 可接受:整数 index(0..N-1)或 string `station_id`。脚本内部扫 `/stations` 找。

---

## 6. 下一步

- **B0-C**:写 `paper3/scripts/build_instance_h5.py`,按本 schema 把 raw txt/csv 转成 `.h5`
- **B0-D**:写 `inspect_h5.py`
- **B0-E/F**:Paper 2 CSV → `.h5`,Paper 3 MILP dataloader 改读 `.h5`

`build_instance_h5.py` 应该支持两个 subcommand 区分来源:
- `build --source paper1 --from BRPWR-HGSADC-SBC/Instances/6_1/ --to resources/h5/6_1.h5`
- `build --source paper2 --from BRP-Cluster/data/canonical/n10/ --to resources/h5/n10.h5 --depot-lat ... --depot-lon ...`
