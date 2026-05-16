## Paper 3 manuscript build.
##   make           -> latexmk single-shot pdf build
##   make watch     -> latexmk -pvc (auto-rebuild on save)
##   make clean     -> remove aux artefacts (keep main.pdf)
##   make distclean -> remove aux artefacts AND main.pdf
##   make figures   -> sync ../results/figures into ./figures (symlinks)

MAIN     := main
LATEXMK  := latexmk -pdf -bibtex -interaction=nonstopmode -halt-on-error -file-line-error

.PHONY: all watch clean distclean figures help

all: figures
	$(LATEXMK) $(MAIN).tex

watch: figures
	$(LATEXMK) -pvc $(MAIN).tex

clean:
	latexmk -c $(MAIN).tex
	rm -f *.bbl *.synctex.gz *.fdb_latexmk *.fls *.run.xml *.bcf

distclean: clean
	rm -f $(MAIN).pdf

figures:
	@mkdir -p figures
	@for f in ../results/figures/*.pdf; do \
		[ -e "$$f" ] || continue; \
		ln -sf "../$$f" "figures/$$(basename $$f)"; \
	done
	@echo "[figures] symlinked $$(ls figures/*.pdf 2>/dev/null | wc -l) pdf(s)"

help:
	@echo "make           build main.pdf"
	@echo "make watch     auto-rebuild on save"
	@echo "make clean     remove aux files (keep pdf)"
	@echo "make distclean also remove main.pdf"
	@echo "make figures   refresh figures/ symlinks from ../results/figures/"
