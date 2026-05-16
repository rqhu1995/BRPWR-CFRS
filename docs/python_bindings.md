# HGSADC-SBC Python bindings (Tier B-1)

**Date:** 2026-04-23  
**Status:** smoke 通过,obj_val 与 C++ CLI 完全一致(260.488 on `10_1`).

## 安装 / 使用

构建 paper3 后,编译 target `hgsadc_sbc_pybind` 会把:

```
build/python/hgsadc_sbc/
├── __init__.py              # Python wrapper (solve_h5 convenience)
├── _hgsadc_sbc.pyi          # type stubs
└── _hgsadc_sbc.*.so         # pybind11 module
```

用法(Python):

```python
import sys
sys.path.insert(0, "/path/to/paper3/build/python")

import hgsadc_sbc

# 高层便捷 API:一行跑完
result = hgsadc_sbc.solve_h5(
    instance_dir="/path/to/Instances_h5",
    nb_stns=10,
    nb_inst=1,
    seed=42,
    ga_time_limit=5.0,
)
print(result.eval.obj_val)           # best objective (float)
print(result.eval.is_feasible)       # True/False
print(result.chrom_truck)            # List[List[int]] — truck visit order
print(result.chrom_repairer)         # List[List[int]] — repairer sequence
```

## 低层 API

若需要手工控制 instance 和 config(例如 paper3 pipeline 里 Stage A 直接把 cluster 构造成 in-memory `Instance`):

```python
from hgsadc_sbc import SolverConfig, Instance, solve

cfg = SolverConfig()
cfg.instance.nb_stns = 10
cfg.instance.instance_dir = "/path/to/Instances_h5"
cfg.algo.seed = 42

# A. 从 HDF5 文件构造
inst = Instance(
    nb_client=10, inst_no="1",
    broken_proportion=None,
    instance_dir="/path/to/Instances_h5",
)

# B. 从 Python 数据构造(Stage A → Stage B handoff)
#    传 nested lists 的 dist_mtx / dissat_table / BCRF / BCRFR / network_info
inst = Instance(
    nb_client=n,
    broken_proportion=None,
    dist_mtx=...,               # (n+1) x (n+1) list of lists
    network_info=[Station(...)],# len n+1, index 0 = depot
    dissat_table=...,           # len n+1, [0] empty placeholder
    priority_table=...,         # len n, 0-indexed
    priority_table_r=...,       # len n, 0-indexed
)

individual = solve(inst, cfg)
```

## Exposed 类型参考

见 `_hgsadc_sbc.pyi`:
- `InstanceConfig` / `OperationsConfig` / `AlgorithmConfig` / `SolverConfig`
- `Station` / `Instance`
- `EvalIndiv` / `Individual`
- `solve(instance, cfg) -> Individual`

## 异常映射

C++ 侧 `std::exception`(含 HDF5 文件缺失、路径错误)→ Python `RuntimeError`。

## 并行

HGSADC-SBC 的 RNG state 在 `Params` 里是 per-instance 的(W1 T1.5 thread-safe refactor)。Python 端用 `concurrent.futures.ProcessPoolExecutor` 并行跑多个 cluster,每 worker 独立 Instance,避开 GIL + 共享状态。不要用 `ThreadPoolExecutor` — GIL 会让 C++ 侧变成串行。

## Known limitations

1. 目前 `Individual` 只暴露了 `chrom_truck` / `chrom_repairer`(visit 序列)。`repositionSchemeVectorTruck` / `repositionSchemeVectorRepairer`(每次装卸的 quantity)还没 expose,需要时加 `py::class_<TruckScheme>` 等。
2. 没有 pickle 支持(fresh Instance 每次要重建)。
3. 没有 progress callback(GA iteration 内不能回调 Python),长跑任务要 `ga_time_limit` 或 `nb_iter_no_imp` 控制。
