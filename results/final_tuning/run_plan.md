# Fixed-Budget OFAT Run Plan

## Protocol

- Training instance: `code/data/small_instances/n60/instance_seed999.h5`.
- Candidate evaluation: 20 algorithm seeds per candidate.
- End-to-end Method C wall-clock budget: `B = 600` seconds.
- Stage A no-improvement stopping is disabled with a large cap.
- Stage B receives the remaining budget after Stage A and solves per-cluster
  routing jobs in parallel.
- Cell wall time is aggregated as Stage A elapsed time plus the slowest Stage B
  cluster elapsed time.
- Selection rule: mean objective first, then mean paired rank, then mean wall
  time.

## Phases

1. `stage_a_cap_sec`: reused prior fixed-budget evidence; selected `120`.
2. `mu`: practical candidate range `[15, 20, 25, 30, 40, 50, 60]`; selected
   `30`.
3. `lambda`: selected `30`.
4. `n_elite`: selected `8`.
5. `n_close`: expanded range `[1, 12]` after an endpoint hit; selected `7`.
6. `alpha`: selected `0.6`.

## Final Parameters

```json
{
  "stage_a_cap_sec": 120.0,
  "mu": 30,
  "lambda": 30,
  "n_elite": 8,
  "n_close": 7,
  "alpha": 0.6
}
```
