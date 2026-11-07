# Fixed LUT support fit: one U50M candidate

The registered fit completed once with no production changes. It used the first five uniform shards (50M rows), the existing 72,576 keys, TRAIN-only support of at least128, and all97 integer offsets from−32 through64. No keys were removed or selected using the development holdout. U/C/M were already exposed development data and were authorized for optimization; the pair-hash70/30 split is not independent final acceptance.

Evidence: `build/experiments/lut-support-U50M-v1/manifest.json`, SHA `ecacb90d275694ebb0177c0675904e42d7949a4d404c1f1d2b7a158ce1526d38`. The table has3,575 supported keys and1,895 nonzero offsets. Observed offsets are[-28,61], fitted values[-24,61]. `fitted_lut.i8` is72,576 bytes, SHA `958eeeeeb63b6098c03974a8d92ce904cdcc169ce69b609bf3de54f34b8b6df5`.

The evaluated prediction is `max(0, plus_median + old_leaf + offset) + frozen_Q64_delta`. Invalid and zero rows stay unchanged. This is a fitted replacement table, not an equivalent representation of the original forest. C++ and independent NumPy fixtures verified clamp order, zero gold, exact objective ties, tanh saturation, support and strict three-stream joining before this fit.

| Development population | Original accuracy | Fitted accuracy | Change | Absolute-error improved | Harmed | Original exact harmed |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| U50M all |99.3639802021|99.3717528191|+0.0077726171|5,482,290|4,526,873|1,496,428|
| U50M TRAIN (35,001,194) |99.3640412330|99.3718842382|+0.0078430052|3,840,191|3,166,694|1,047,072|
| U50M development holdout (14,998,806) |99.3638377803|99.3714461398|+0.0076083594|1,642,099|1,360,179|449,356|
| U1M sample |99.3653859507|99.3731024657|+0.0077165151|109,499|90,308|29,794|
| M1M sample |98.6941389692|98.7039504636|+0.0098114944|45,228|36,590|10,818|
| C1M sample |98.5247269341|98.5288759395|+0.0041490054|62,470|51,801|14,793|
| F62-200K (part of M) |95.1738262529|95.1738262529|0|0|0|0|

U50M introduces1,300,124 new overestimates. Aggregate gains therefore do not imply zero harm. U1M overlaps U50M and adds no independent coverage. Full U500M/M100M/C1B results cannot be inferred from these development comparisons.

The process was SIGSTOP-paused once as a complete verified process group to allow C's single U100M measurement, then resumed and exited0. It was not restarted or refitted; `pause-events.json` records the scheduling interruption. Fitter CPU/wall is not estimator performance evidence.

L120 uses a different endpoint delta. Its joint regression is separately owned and recorded at `build/experiments/lut-U50M-l120-joint-v1`; the fixed table is reused without retraining or key selection. Those results and any later production native validation are separate evidence. This fit provides no runtime, RSS, platform time-score or final-package acceptance claim.
