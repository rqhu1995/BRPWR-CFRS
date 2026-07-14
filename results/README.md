# Paper 3 results

Use `final_tuning/` as the only tuning result folder.

- `final_tuning/final_params.json` is the source of truth for the accepted
  parameters used in the remaining experiments.
- `final_tuning/phase_summaries/` contains compact evidence tables.
- `_archive/` contains non-tuning historical result sets kept for audit only.
  Raw and superseded parameter-tuning archives were deleted after final
  acceptance; use `final_tuning/` as the complete tuning record.

New formal experiment outputs should be created as separate top-level folders
beside `final_tuning/`, for example `main_comparison/` or
`problem_parameter_configs/`.
