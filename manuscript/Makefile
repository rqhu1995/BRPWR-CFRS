## Paper 3 manuscript build.
##   make             -> latexmk single-shot pdf build
##   make watch       -> latexmk -pvc (auto-rebuild on save)
##   make clean       -> remove aux artefacts (keep main.pdf)
##   make distclean   -> remove aux artefacts AND main.pdf
##   make sync-figures -> copy fresh PDFs from ../code/results/figures into ./figures
##                       (manual: only when experiment output has changed)
##
## Figures under ./figures/ are real PDF copies, not symlinks. The manuscript
## directory is intentionally self-contained so writing-only machines can pull
## just `manuscript/` and build without `code/`.

MAIN     := main
LATEXMK  := latexmk -pdf -bibtex -interaction=nonstopmode -halt-on-error -file-line-error
FIGSRC   := ../code/results/figures

.PHONY: all watch clean distclean sync-figures help

all:
	$(LATEXMK) $(MAIN).tex

watch:
	$(LATEXMK) -pvc $(MAIN).tex

clean:
	latexmk -c $(MAIN).tex
	rm -f *.bbl *.synctex.gz *.fdb_latexmk *.fls *.run.xml *.bcf

distclean: clean
	rm -f $(MAIN).pdf

# Manual sync from the experiment-side figures dir. Only the figures the paper
# actually uses are listed — to add a new one, drop it here.
PAPER_FIGS := \
  fig_alpha_sensitivity.pdf \
  fig_tuning_summary.pdf \
  fig_sensitivity_Q.pdf \
  fig_sensitivity_T.pdf \
  fig_sensitivity_cluster_size.pdf \
  fig_sensitivity_broken.pdf

sync-figures:
	@mkdir -p figures
	@for f in $(PAPER_FIGS); do \
		if [ -f "$(FIGSRC)/$$f" ]; then \
			cp "$(FIGSRC)/$$f" "figures/$$f"; \
			echo "[sync] $$f"; \
		else \
			echo "[skip] $(FIGSRC)/$$f not found"; \
		fi; \
	done

help:
	@echo "make              build main.pdf"
	@echo "make watch        auto-rebuild on save"
	@echo "make clean        remove aux files (keep pdf)"
	@echo "make distclean    also remove main.pdf"
	@echo "make sync-figures copy fresh PDFs from ../code/results/figures/ (manual)"
