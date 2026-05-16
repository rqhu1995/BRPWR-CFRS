# Paper 3 — CFRS for the static BRP with broken bikes and on-site repair

Final paper in the BRP series (Paper 1: MILP + metaheuristic on the dual-fleet
problem; Paper 2: HGS-UC clustering for very large instances; Paper 3: combine
the two via a Cluster-First Route-Second decomposition with a bivariate UDF).

## Two top-level subtrees

```
paper3/
├── code/         experiments and source — runs on the experiment host
└── manuscript/   LaTeX writing — self-contained for writing-only machines
```

The split is deliberate: heavy artefacts (instances, EUDF caches, raw runs)
live under `code/` and are gitignored. The `manuscript/` subtree carries
everything a writing-only machine needs (LaTeX source, figures, refs PDFs,
project docs) and is fully tracked.

## Reuse map: how Paper 3 depends on Papers 1 & 2

Paper 3 reuses two earlier codebases by **vendor-copy + fork**, not via git
submodule or FetchContent:

| `paper3/code/pipeline/...`         | Forked from                          | Status                       |
|------------------------------------|--------------------------------------|------------------------------|
| `clustering/hgs_euc/`              | `rqhu1995/BRP-Cluster` (Paper 2)     | Extended with E-ATS (Paper 3 contribution) |
| `routing/hgsadc_sbc/`              | `rqhu1995/BRPWR-HGSADC-SBC` (Paper 1)| Bit-perfect equivalent (verified 2026-04-28) |

The Method A baseline (Paper 1 MILP) is **not** copied in; it runs as a
subprocess against the standalone `rqhu1995/BRPWR-Gurobi` repo. Point the
driver at it via:

```sh
export BRPWR_GUROBI_ROOT=/path/to/brp-series/paper1/BRPWR-Gurobi
```

(`pipeline/driver/dispatch_gurobi.py` reads this env var; default assumes the
`brp-series/paper1/BRPWR-Gurobi` layout used in this workspace.)

## Quickstart

**Writing-only machine (Mac / local)**

```sh
git clone git@github.com:rqhu1995/brp-paper3.git paper3
cd paper3/manuscript
make             # builds main.pdf
```

That is sufficient. No `code/` build needed; figures and refs are tracked.

**Experiment host (remote / WSL2)**

```sh
git clone git@github.com:rqhu1995/brp-paper3.git paper3
cd paper3/code

# Build the C++ pipeline (clang + Ninja, see CMakePresets.json)
cmake --preset release
cmake --build --preset release

# Python deps
pip install -r requirements.txt

# Provide the BRPWR-Gurobi sibling repo for Method A baselines
git clone git@github.com:rqhu1995/BRPWR-Gurobi.git ../../paper1/BRPWR-Gurobi
```

## What is and isn't in this repo

Tracked:
- All source under `code/` (C++ pipeline, Python driver, experiment scripts)
- LaTeX manuscript and aggregated experiment summaries (`code/results/*/summary.csv`)
- Figures embedded by the manuscript (`code/results/figures/` and `manuscript/figures/`)
- Literature PDFs and project markdown under `manuscript/{refs,docs}/`

Not tracked (see `.gitignore`):
- Instance data (`code/data/`, ~2.6 GB)
- Precomputed EUDF / edge caches (`code/cache/`, `code/pipeline/cache/`, ~600 MB)
- Per-seed raw runs and pickled solutions under `code/results/*/`
- Build directories, Python bytecode, LaTeX byproducts
