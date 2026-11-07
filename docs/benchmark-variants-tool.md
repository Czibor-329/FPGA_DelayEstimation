# U100M single-measurement runner

The latest user instruction is **one local measurement per candidate and dataset**. `tools/benchmark_variants.py` rejects the old repeated phases and block arguments. It imports the frozen evaluator without changing it. It has no repeated-output deletion, score reuse or retry mechanism. All newly created outputs remain.

Register each variant as `historical` or `execute_once`. Variants run in registration order, each at most once. Historical mode selects the original first matching run, even when its original summary contains later repetitions; it cannot select the fastest repetition. Existing D/U100M must use historical mode. New execution scans summary evidence under `build/eval` and `build/benchmarks` for any earlier attempt with the same binary SHA and input SHA, regardless of package path or success. Such an attempt blocks new inference. The coordinator must confirm that no evidence outside those inventory directories has been missed.

Supported IDs are D, C, Q, L, P and R. P is position-carry plus CSV; R is lead32 prefetch plus CSV. P/R require an explicit `expected_output` exactly equal to the frozen D/C SHA and bytes below. Once C has run, later registrations inherit its original `build/benchmarks/dc-u100m-single-v1/summary.json` and C run record; imports of imports are rejected. A fully SIGSTOP-paused fitting process is ignored by the active-work check, while any running child still blocks measurement.

The two new model IDs `FIT` and `L120-FIT` are also supported. They use the original DIRECT flags with the frozen fitted table, respectively without and with exact L120. CSV/P/R are disabled. Each receives its own full strict score; their outputs are not required to match D/C. Package and asset binding, one execution per binary/input, and resource limits are unchanged.

```json
{
  "schema": 2,
  "variants": [
    {
      "id": "D", "mode": "historical",
      "binary": {"path": "build/release-smoke/direct/bin/estimate", "bytes": 123, "sha256": "REPLACE"},
      "assets": {"path": "build/release-smoke/direct/bin/assets", "tree_sha256": "REPLACE"},
      "package": {"path": "dist/candidates/ring-direct-20261104.zip", "bytes": 123, "sha256": "REPLACE"},
      "historical": {
        "summary": {"path": "build/eval/lut-direct-request100m-five/summary.json", "bytes": 123, "sha256": "REPLACE"},
        "run_record": {"path": "build/eval/lut-direct-request100m-five/0001-r01.run.json", "bytes": 123, "sha256": "REPLACE"},
        "evaluator_sha256": "25a7771d91efe2db86e9d91baf5b5a4238c75f13d93a5d3a3dc1fd29159b8565"
      }
    },
    {
      "id": "C", "mode": "execute_once", "unmeasured_confirmed": true,
      "binary": {"path": "build/release-smoke/csv-fast/bin/estimate", "bytes": 123, "sha256": "REPLACE"},
      "assets": {"path": "build/release-smoke/csv-fast/bin/assets", "tree_sha256": "REPLACE"},
      "package": {"path": "dist/candidates/ring-csv-fast-20261104.zip", "bytes": 123, "sha256": "REPLACE"}
    }
  ],
  "protected_reference_outputs": []
}
```

These are placeholders, not executable identities. Optional package must match the selected binary and all22 adjacent assets and fit decimal100MB. All variants bind the same asset tree. D/C must produce the registered U100M output,4,013,315,432 bytes, SHA `d51431da61f337174faf2695e3a7a7b2bb16f2cb567cda4b7f6ff7f6bc5e289b`. Q/L may provide their own optional `expected_output` `{bytes,sha256}`; each receives its own complete strict score and need not match another model's output.

Historical import requires a passed original summary with complete input/golden/artifact hash closure, exact binary/assets identity, pinned original evaluator, unchanged strict scorer, original first run JSON, complete strict score, real output identity, resource evidence and unchanged retained-output stat. Small source JSON/log files receive current hashes. The historical CSV is not rehashed or rescored: its original full SHA and completed closure remain the identity evidence, with unchanged current stat explicitly recorded. Original files are never modified. A newly bound ZIP matching old binary/assets establishes payload lineage; it does **not** retroactively turn the old command into a native package invocation. Existing D/U100M had `--graph/--model` and remains labelled non-native.

After the coordinator confirms an exclusive performance window:

```sh
python3 tools/benchmark_variants.py \
  --variants-manifest build/campaign/dc-single-registration.json \
  --out-dir build/benchmarks/dc-u100m-single-v1 --exclusive-window-confirmed
```

Only unmeasured versions start a process. New runs use CPU2 and native `binary -in INPUT -out OUTPUT`, real CSV output, RSS≤2,000,000,000 bytes and sampled threads=1. Hashing/scoring happen after estimator exit. Every new output receives a complete strict score. A known-active-workspace process check supplements the coordinator's window decision; it cannot prove all Windows workloads idle.

Fixed request: `build/samples/uniform-screen100m.request.csv`,100M rows,3,519,703,933 bytes, SHA `f43eda27d655796901a9108d39d6cba3d13880406825947c76b66794e643cf61`. Golden: `uniform-screen100m.csv`,4,013,337,289 bytes, SHA `20377950745e955b46175387aece80f71afe7c10ac54ab8333856b72106e6d48`. Identity hashing warms cache; no cold-cache claim is made. Free space must cover each new version's retained output of at most4,014,000,000 bytes plus512MiB. Historical outputs remain in place. No deletion is performed.

Reports contain actual complete-process CPU/user/system/wall, available init/query CPU and query user/system, RSS, sampled threads, original platform and start time, command and payload identity. Fault/context counters are unavailable from the frozen wait4 runner and remain null. The same100M input rows count once; inherited measurement rows and new execution rows are separately labelled and never called independent samples.

Cross-version CPU ratios and differences are **single observations**, accompanied by time gaps, platform identity and invocation differences. They are not controlled paired comparisons or causal speedup estimates. There is no sample variance, repeated consistency proof or composite score. Platform time score stays null. The user's approximate12-second actual-platform100M screening target is separate, unobserved and **not a local gate**. No local or platform100M seconds are converted with a1B scoring formula.

Small mock tests cover incomplete registration, repeat rejection, existing measurements, original first-run selection, changed identities, strict scoring, wait4 CPU decomposition, retention, row counting and report scope. No estimator or corpus is used:

```sh
python3 tools/benchmark_variants.py --self-test --exclusive-window-confirmed \
  --out-dir build/evaluation-audit-selftest/benchmark-variants-single-v1
```

The earlier repeated-phase draft was never executed. Its planned8/6-run protocol and score-reuse/deletion checks are superseded by this policy.
