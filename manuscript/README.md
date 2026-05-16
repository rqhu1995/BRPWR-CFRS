# Paper 3 manuscript (LaTeX)

elsarticle (Elsevier) skeleton for the static BRP with broken bikes and on-site
repair. Mirrors the section structure of Paper 2 (`BRP-Cluster/paper.md`),
extended to cover bivariate UDF and dual-fleet operations.

## Build

```sh
make             # latexmk -> main.pdf
make watch       # auto-rebuild on save
make clean       # remove aux files (keep main.pdf)
make distclean   # also remove main.pdf
make figures     # symlink ../results/figures/*.pdf into ./figures/
```

## Layout

```
manuscript/
├── main.tex           # entry point (frontmatter + \input each section)
├── preamble.tex       # packages and \TODO{} / domain shortcuts
├── refs.bib           # bibliography (seed entries; expand as text fills in)
├── Makefile
├── sections/
│   ├── 01_introduction.tex
│   ├── 02_problem.tex
│   ├── 03_framework.tex
│   ├── 04_algorithm.tex
│   ├── 05_experiments.tex
│   └── 06_conclusion.tex
└── figures/           # symlinks managed by `make figures`
```

Each section file starts with a comment block outlining the intended content
and ends with `\TODO{...}` placeholders. Replace the `\TODO{}` blocks as the
draft is filled in.

## Conventions

- Notation shortcuts (e.g. `\udfp{p}{b}`, `\loadtime`, `\trucktime`) live in
  `preamble.tex`. Add new commands there, not inline.
- Cite Paper 1 as `\citet{hu2025hybrid}` and Paper 2 with its own forthcoming
  citekey (TBD on submission).
- Figures live in `../results/figures/` and are symlinked in via
  `make figures`. Reference them with `figures/fig_<name>.pdf`.
- `lineno` (line numbers) is on for review; remove from `preamble.tex` before
  camera-ready.
