# Final tuning

This is the canonical compact record for the Paper 3 Stage A fixed-budget OFAT
tuning. The accepted parameters are stored in `final_params.json`. The
[archived tuning snapshot](https://github.com/rqhu1995/BRPWR-CFRS/tree/94b8ddfb43f92354bc47aec613d0d30c649c7662/results/final_tuning)
contains the compact evidence tables and publication figure.

Final selected Stage A parameters:

- `stage_a_cap_sec = 120`
- `mu = 30`
- `lambda = 30`
- `n_elite = 8`
- `n_close = 7`
- `alpha = 0.6`

The Method C end-to-end wall-clock budget used during tuning is `B = 600`
seconds. `stage_a_cap_sec` is the Stage A cap inside that fixed budget.

Selection rule: mean objective first, then mean paired rank, then mean wall
time. Each candidate was evaluated on one 60-station training instance with 20
algorithm seeds.

Notes:

- Phase 1 reuses the prior fixed-budget evidence table and selects
  `stage_a_cap_sec = 120`.
- Phase 2 uses the practical `mu` candidate range `[15, 60]` and selects
  `mu = 30`.
- `n_close = 7` was selected at the old `[1, 7]` endpoint, so the range was
  expanded to `[1, 12]`; `n_close = 7` remained the winner and is no longer a
  boundary point.
- Raw and superseded tuning archives were deleted after final acceptance. The archived
  snapshot holds the complete tuning record.
