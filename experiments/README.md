# Paper 3 Experiment Scripts

This folder is organized around the final 600-second experiment plan.

## Active Folders

```text
experiments/
  tuning/
  benchmark_gurobi/
  main_comparison/
  problem_configs/
  validation/
```

## Tuning

- `tuning/fixed_budget_ofat.py`: accepted fixed-budget OFAT tuning driver.
- `tuning/configurator_common/`: shared tuning helper code.
- `tuning/plot_*`: accepted tuning plotting scripts.

The accepted tuning result is stored in:

```text
code/results/final_tuning/
```

## Gurobi Benchmark

- `benchmark_gurobi/run_gurobi.py`: Method A wrapper.
- `benchmark_gurobi/run_small_5inst_method_a.sh`: batch launcher.
- `benchmark_gurobi/run_small_5inst_method_a_cells.sh`: selected-cell launcher.

Final benchmark settings:

- CPU time limit: 600 seconds.
- Threads: 1.
- Gurobi heuristics: 0.
- MIP start: trivial feasible start from the wrapper.

## Main Comparison

- `main_comparison/orch_method_b.py`: Method B full-problem HGSADC-SBC.
- `main_comparison/orch_method_c.py`: Method C end-to-end runner.
- `main_comparison/orch_method_c_two_phase.py`: Method C two-phase runner.
- `main_comparison/collect_5inst_results.py`: aggregation helper.
- `main_comparison/curate_paper_results.py`: table-curation helper.

## Problem Configurations

- `problem_configs/orch_method_c_sweeps.py`: final five-instance Method C
  configuration-sweep runner for `T`, `Q`, broken-bike rate, and cluster target
  size.

Do not use the archived seed-42 sensitivity scripts for final paper tables.

## Archive

Old launchers, seed-42 sensitivity scripts, 3600/7200-second scripts, and
legacy monitors are archived outside this active project under:

```text
/home/runqiu/brp-series/paper3_archived/code/experiments/_archive/2026-06-07_pre_final_600s/
```
