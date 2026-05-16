# Paper 3 manuscript (LaTeX)

`elsarticle` (Elsevier) submission skeleton for the static BRP with broken
bikes and on-site repair. Target: Transportation Research Part E.

This directory is **self-contained**: a writing-only machine can clone the
repo, ignore `../code/`, and build the PDF here with just a LaTeX
distribution. Figures and references live as real files inside this tree.

## Build

```sh
make              # latexmk -> main.pdf
make watch        # auto-rebuild on save
make clean        # remove aux artefacts (keep main.pdf)
make distclean    # also remove main.pdf
make sync-figures # copy fresh PDFs from ../code/results/figures/ (manual)
```

The `sync-figures` target only needs to run when the experiment side has
produced updated plots; otherwise the existing `figures/*.pdf` are stable.

## Layout

```
manuscript/
├── main.tex          # entry point: frontmatter + \input each section
├── preamble.tex      # packages, domain shortcuts, \TODO{} macro
├── refs.bib          # bibliography
├── Makefile
├── main.pdf          # committed so writing machines can preview without rebuild
├── sections/
│   ├── 01_introduction.tex
│   ├── 02_problem.tex
│   ├── 03_framework.tex
│   ├── 04_algorithm.tex
│   ├── 05_experiments.tex
│   └── 06_conclusion.tex
├── figures/          # real PDF copies (not symlinks) the manuscript embeds
├── refs/             # literature PDFs cited or directly referenced
│   ├── Paper1.pdf  Paper2.pdf
│   ├── multi_vehicle_static_brp.pdf
│   ├── green_repositioning_brp.pdf
│   └── kaspi_2017_udf/
└── docs/             # all project markdown (design, planning, briefings)
```

## Conventions

- Notation shortcuts (`\udfp{p}{b}`, `\loadtime`, `\trucktime`, …) live in
  `preamble.tex`. Add new macros there, not inline.
- Fonts: `newtxtext` + `newtxmath` (Times Roman) loaded in `preamble.tex`.
- `lineno` (line numbers) is on for review; remove before camera-ready.
- Figures: drop new PDFs into `figures/` directly, or regenerate on the
  experiment side and run `make sync-figures`.
