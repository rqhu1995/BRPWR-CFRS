# BRPWR-CFRS

[简体中文](README.zh-CN.md)

Code and experiment drivers for *A Cluster-First, Route-Second Decomposition
Method for the Static Bike Repositioning Problem with Broken Bikes and On-Site
Repair* (Paper 3). The problem jointly plans overnight truck repositioning and
on-site repair to minimize expected user dissatisfaction after service. The
LaTeX manuscript is maintained in a separate repository.

## Implementation

| Method | Implementation | Scope |
| --- | --- | --- |
| A | [Gurobi wrapper](experiments/benchmark_gurobi/run_gurobi.py) | Time-indexed MILP on the full instance. Calls the separate [BRPWR-Gurobi no-emission branch](https://github.com/rqhu1995/BRPWR-Gurobi/tree/no-emission). |
| B | [HGSADC-SBC](pipeline/routing/hgsadc_sbc/) and [batch driver](experiments/main_comparison/orch_method_b.py) | Truck and repairer routing on the full instance. |
| C | [HGS-EUC](pipeline/clustering/hgs_euc/), [HGSADC-SBC](pipeline/routing/hgsadc_sbc/), and [Python driver](pipeline/driver/run_end_to_end.py) | Stage A partitions stations using estimated reductions in dissatisfaction. Stage B solves the routing subproblem for each cluster with one truck and one repairer by default. |

The Python driver slices the station arrays, travel-time matrix, and inventory
tables directly from the input HDF5 file. It retains the depot in each
subproblem and dispatches cluster solves to separate processes.

## Experimental data

The instances through 500 stations come from Hu, Szeto, and Ho (2025), whose
data are derived from the Citi Bike benchmarks of Ho and Szeto (2017).
The 800-, 1,000-, and 2,000-station instances use samples from a pool of 2,117
Citi Bike stations in Manhattan and Brooklyn, with asymmetric road travel times
recomputed using OSRM driving routes. Extended user dissatisfaction function
(EUDF) tables use historical rental and return rates following Kaspi, Raviv, and
Tzur (2017). [Hu et al. (2025)](https://doi.org/10.1016/j.tre.2025.104155) ·
[Ho and Szeto (2017)](https://doi.org/10.1016/j.trb.2016.11.003) ·
[Kaspi et al. (2017)](https://doi.org/10.1080/0740817X.2016.1224960)

| Use | Station counts | Instance files |
| --- | --- | --- |
| Stage A calibration | 60 | `data/n60/instance_seed999.h5` |
| Small-scale benchmark | 60, 200, 300 | `data/n<N>/instance_seed<S>.h5`, five instances per size |
| Large-scale comparison | 400, 500, 800, 1,000, 2,000 | Same layout, five instances per size |
| Problem configurations | Large-scale sizes | Base instances with variations in time budget, truck capacity, broken-bike rate, or target cluster size |

The main comparison and sensitivity batches use instance seeds `100–104`.
An instance seed identifies the input file. An algorithm seed controls one
solver run on that file. For a broken-bike variant with rate `r`, the sweep
driver replaces each initial broken inventory with
`round(r × max(0, target_usable − current_usable))`, capped at the available
dock capacity `capacity − current_usable`.

The OneDrive archive [`Paper3-BRPWR-CFRS-Data.zip`](https://1drv.ms/u/c/a3923f0dde9a4535/IQDUIn3sS95dR6fWwCyZyHbyAVHtk2n1Sq4UZ2XAtflILsk) contains the 40 benchmark
instances, the 60-station calibration instance, and a six-station sample
under `data/`. Extract the archive at the repository root so `data/` sits
next to `CMakeLists.txt`.
The Git repository and the code ZIP include the [Stage A configuration](data/scripts/stage_a_largeN.ini)
and [Method B single-host driver](data/scripts/run_method_b.py).
Raw result directories are stored on the experiment host. Earlier tuning
plots and validation tables are in the [archived code revision](https://github.com/rqhu1995/BRPWR-CFRS/tree/94b8ddfb43f92354bc47aec613d0d30c649c7662).
[Accepted tuning parameters](results/final_tuning/final_params.json) and
[validation reports](experiments/validation/) are versioned with the code.

### HDF5 schema

Each instance is one HDF5 file. `N` excludes the depot. `Cmax` is the largest
station capacity. Bike inventories and capacities are counts. Travel and service
times use seconds.

| HDF5 path | Contents |
| --- | --- |
| Root attributes | `schema_version=1`, `units_time=seconds`, `num_stations`, `capacity_max`, `source_raw`, and `generated_at` |
| `/depot`, `/stations` | Depot metadata and length-`N` station arrays. Station fields are `station_id`, `name`, `latitude`, `longitude`, `capacity`, `current_usable`, `target_usable`, and `current_broken`. Coordinates can be missing in converted legacy instances. |
| `/time_matrix` | `(N+1) × (N+1)` travel times. Row and column 0 are the depot. Row and column `i+1` correspond to position `i` in the station arrays. |
| `/eudf/dissat_table`, `/eudf/bcrf_truck`, `/eudf/bcrf_repair` | `N × (Cmax+1) × (Cmax+1)` arrays indexed by station position, usable count `p`, and broken count `b`. These hold EUDF and the truck and repairer benefit-to-cost ratios used by HGSADC-SBC. Values outside the station's feasible inventory triangle `p+b ≤ capacity` are padded with `NaN`. |
| `/eudf/linear_diss/<i>` | Fitted planes for the MILP approximation of EUDF, keyed by zero-based station position. Columns are `p,b,alpha,beta,gamma,slack`. |

In `clusters.json`, station numbers are one-based matrix indices. The
`/stations/station_id` strings are source-system IDs and can have different
values.

[build_instance_h5.py](scripts/build_instance_h5.py) packs legacy inputs into
this schema. The `paper1` reader accepts the shared Paper 1 and Paper 3 text
format. It expects tab-separated `station_info_<N>.txt` and
`time_matrix_<N>.txt`, space-separated `dissat_table_<i>.txt`,
`BCRF_<i>.txt`, and `BCRFR_<i>.txt`, and comma-separated
`linear_diss_<i>.txt`, where `i` is the one-based station row. The `paper2`
reader converts `station_data.csv` and `duration_matrix.csv` from the
no-repair study. It converts minutes to seconds and populates only the `b=0`
slice of EUDF, so Paper 3 repair experiments require the bivariate data.

## Build and sample run

The build below uses Linux, GCC with C++20 support, CMake, Ninja, the HDF5 C
library and headers, and Python 3.10 or later with development headers.
CMake fetches the remaining C++ dependencies. The same Python environment is
used to build the bindings and run the driver. The checked-in CMake presets
specify compiler paths for the experiment host. On macOS, use GNU GCC. Apple
Clang with libc++ fails to compile the routing timer.

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install h5py numpy pandas
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++ -DPython_EXECUTABLE="$(command -v python)"
cmake --build build --parallel
```

The sample `data/smoke/6_1.h5` in the OneDrive data archive comes from the
public six-station Paper 1 instance. It exercises the data reader and both
solvers.

```bash
python scripts/inspect_h5.py data/smoke/6_1.h5 --ls
PYTHONPATH=pipeline python -m driver.run_end_to_end \
  --instance "$PWD/data/smoke/6_1.h5" --output-dir results/smoke \
  --num-stations 6 --num-clusters 2 --min-cluster-size 2 --max-cluster-size 4 \
  --stage-a-vehicle-capacity 25 --route-time-budget 7200 --seed 42 \
  --max-workers 2 --ga-time-limit 2 --nb-iter-no-imp 100
```

A completed run writes `clusters.json` (partition and Stage A metrics),
`per_cluster.csv` (Stage B objectives, feasibility, and timing by cluster),
and `summary.json` (configuration, budgets, and aggregate routing metrics).
`--resume-from` reuses a saved partition and reads the original HDF5 file at
the path recorded in the JSON. In the routing outputs, `dissat` and
`stage_b.aggregate.total_dissat` are the unscaled EUDF sums.
The reported solver objective `obj_val` includes twice the EUDF sum, a small
time tie-breaker, and any capacity penalty. Emission is reported as a
diagnostic with zero objective weight. The table generator uses `obj_val`
for Methods A and B and `stage_b.aggregate.total_obj` for Method C.

The routing smoke test takes an external instance. The other three native
tests run without experiment data.

```bash
ctest --test-dir build --output-on-failure -E '^hgsadc_sbc_smoke$'
build/tests/hgsadc_sbc_smoke data/smoke 6 1
```

The sample can also be generated directly from the public source files.

```bash
git clone --depth 1 https://github.com/rqhu1995/BRPWR-Gurobi.git ../BRPWR-Gurobi
python scripts/build_instance_h5.py --source paper1 \
  --from ../BRPWR-Gurobi/resources/datasets/6_1 --to data/smoke/6_1.h5
```

## Experiment drivers and results

| Entry point | Experiment and output |
| --- | --- |
| [run_gurobi.py](experiments/benchmark_gurobi/run_gurobi.py) | Method A. Supply `--brpwr-root` and `--python` for the external solver checkout and an environment with a full academic or commercial Gurobi license. Writes `result.csv` with bounds and MIP gap and `run.log`. |
| [run_method_b.py](data/scripts/run_method_b.py), [orch_method_b.py](experiments/main_comparison/orch_method_b.py) | Method B. The single-host driver writes to the specified `--csv` path. The batch driver writes `cell_n<N>_inst<S>_algo<A>.csv` for each instance and algorithm seed. |
| [orch_method_c.py](experiments/main_comparison/orch_method_c.py), [orch_method_c_two_phase.py](experiments/main_comparison/orch_method_c_two_phase.py) | Method C. Runs individual cells or dispatches Stage A and Stage B as separate job batches, then assembles cell summaries. |
| [fixed_budget_ofat.py](experiments/tuning/fixed_budget_ofat.py), [problem_configs/](experiments/problem_configs/) | Stage A parameter calibration and problem-parameter sweeps. Accepted values are under [results/final_tuning/](results/final_tuning/). |
| [generate_eatsguard_effective_tables.py](scripts/generate_eatsguard_effective_tables.py) | Reads experiment outputs under `results/final_600s/` and `results/final_600s_eatsguard/`. Writes effective comparison tables and validation checks. |

The baseline operating limits are `Q=25` bikes per truck, `T=7200` seconds
per route, 60 seconds per bike for loading or unloading, and 300 seconds per
bike for repair. Solver time is a separate budget. The main comparisons use a
600-second compute limit and 20 algorithm seeds for Methods B and C. The
accepted Stage A time cap is 120 seconds. For an equal-budget Method C run,
the driver subtracts Stage A elapsed time from the total solver budget and
allocates the remainder to each Stage B solve, subject to the configured
minimum. With `--total-budget`, Stage B needs at least one worker per cluster.

The experiment batch scripts contain workstation-specific paths. Configure their
data, interpreter, and worker settings for the experiment environment. The
single-instance driver takes explicit paths and runs independently of that
batch setup.
