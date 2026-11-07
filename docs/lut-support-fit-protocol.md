# Fixed LUT support experiment

`tools/fit_lut_support.py` and `tools/fit_lut_support.cpp` implement one offline candidate. Production sources, the original forest LUT and frozen submission packages are not changed.

Training is U01 through U05, exactly five 10M-row shards. The original directed normalized coordinate-pair hash selects TRAIN with `hash % 10 < 7`; the complementary partition is a development holdout. User authorization permits U/C/M optimization, so this is not represented as independent final acceptance.

The 72,576 existing keys and all feature thresholds remain fixed. Only valid, nonzero TRAIN rows count toward support. A key needs at least 128 such rows. Every integer offset from −32 through +64 is evaluated using the exact official double `1-tanh(4*abs(prediction-gold)/gold)` expression and the gold=0 exact-match rule. Scores accumulate in a double matrix of 56,318,976 bytes. No extra relative-error weighting is applied. Exact accumulator ties prefer zero, then `(abs(offset), offset)`. The holdout never selects offsets, removes keys or changes support thresholds.

The candidate prediction is:

```text
raw = plus_median + original_leaf[key]
envelopeDelta = frozen_Q64_prediction - max(0, raw)
candidate = max(0, raw + offset[key]) + envelopeDelta
```

The clamp must occur after adding the new offset. Adding an offset to an already clamped baseline would optimize a different prediction. Invalid/zero rows retain the frozen prediction. Eligible envelope deltas must be nonnegative. The persisted fitted leaf is `original_leaf + offset`, with an explicit int8 range check; it is a new model, not an equivalent encoding of the original forest.

Only compact v2 is accepted: `RDLUTC02`, layout `(7,4)`, a 16-byte header and 28 bytes per row. The first 16 bytes contain key, plus_median, prediction and flags; six raw u16 values contain source x/y/port ID and target x/y/port ID. C++ independently parses each CSV `SRB_x_y/port_name`, using all 496 raw names from the frozen architecture. Golden and prediction From/To, the compact raw tuple, delay values, flags, headers, row counts and EOF are checked on every training and evaluation pass. The original 16-byte compact v1 cannot train.

The wrapper binds the collection manifest, collector binary, all frozen source dependencies, original LUT, raw-name table and every golden/predicted/compact file. It hashes and records size/mtime/ctime before execution, then rehashes all inputs after both passes. It refuses existing output directories and records failures instead of publishing a passed manifest. No large file is loaded into memory.

After fitting, the same table is evaluated on all 50M rows, separately on TRAIN/holdout/all, and on the existing U1M/C1M/M1M/F62-200K diagnostics. Reports keep absolute-error improved/harmed/equal distinct from official-score changes, because double tanh can saturate. They also report original-exact harms, new overestimates and prediction direction. F62-200K belongs to M100M and does not add independent coverage.

The frozen delta contains Q64 only. Combining this table later with axis56 requires a joint regression using the already selected table, without reselecting offsets from evaluation results.

Run small tests without accessing the training corpus:

```sh
python3 tools/fit_lut_support.py --self-test --cpu 0 --out-dir build/evaluation-audit-selftest/lut-support-next
```

The fixtures independently compare all 97 choices against NumPy, including negative-clamp behavior, gold=0, tanh saturation, support 127/128, inactive/zero rows, envelope-after-clamp, holdout harm retention and malformed joins. They do not run an estimator.

After coordinating CPU/I/O with the active campaign, run the one registered experiment:

```sh
python3 tools/fit_lut_support.py --cpu 0 \
  --training-manifest build/experiments/lut-compact-U50M-v1/manifest.json \
  --collector-manifest build/experiments/lut-compact-q64-v2/manifest.json \
  --out-dir build/experiments/lut-support-U50M-v1
```

The training manifest must be `status: passed`, bind `collector_manifest: {path,bytes,sha256}`, and contain ordered `inputs` with `name`, `rows`, and `golden`/`predicted`/`compact` identities. Outputs include `offsets.i8`, `fitted_lut.i8`, a guarded standalone `fitted_lut_support.hpp`, per-key support/objective `table.csv`, split comparison `results.json`, and the complete identity `manifest.json`. No output is automatically promoted to production.
