# Same-package campaign evidence

`tools/report_campaign_candidate.py --native-from-expected` reuses the U1M
execution already present in the four-case native expected validation. It requires
the existing U1M to use the two-column request format. It does not run the model,
rescore CSVs, or count those sample rows as full-population coverage.

The reporter accepts both source-provenance flags used by the existing packagers:
`all_manifest_dependencies_exactly_match_commit` and
`all_manifest_compiled_dependencies_exactly_match_commit`. Every declared flag
must be true, and every compiled dependency still has to match the PGO manifest
and archived commit exactly. This is not a claim that the current working tree
equals the compiled source or that a bit-identical rebuild was executed.

If the native validator supplies package, summary SHA, or evaluator SHA, the
reporter verifies each against the selected package and native summary. Output
hashes must map unambiguously to the four recorded inputs and expected oracles.

For L120-FIT, use these already completed evidence paths:

```text
--package dist/candidates/ring-l120-fit-u50m-20261104.zip
--extraction build/release-smoke/l120-fit-u50m/extraction.json
--pgo build/pgo/l120-fit-u50m-01/manifest.json
--provenance build/release-provenance/l120-fit-u50m/provenance.json
--expected-summary build/eval/l120-fit-u50m-native-development/runs/summary.json
--expected-validation build/eval/l120-fit-u50m-native-development/manifest.json
--expected-manifest build/experiments/lut-U50M-l120-joint-v1/manifest.json
--native-from-expected
```

Explicitly supply `--u-summary`, `--m-summary`, and `--c-summary` for the same
selected package. Do not let the historical Q64 defaults stand in for missing
candidate results. Supply a fresh `--out-dir`; existing reports are immutable.
While full U500M, M100M, or C1B evidence is missing, use `--draft`. The Markdown
report separately shows U1M/C1M/M1M/F62-200K, and cannot substitute them for a
complete population. F62-200K belongs to M100M.

Only one local execution per candidate and input is required. Local CPU/wall/RSS
remain measurements, not a platform time or composite score. All platform scores
remain null until actual matching platform evidence is available. The 1B target
of 72 seconds and the approximate 100M screening target of 12 seconds are distinct.

The reporter hashes the selected ZIP and small build/provenance archives. Run
report generation outside an exclusive timing window. Its evidence-binding
functions can be checked against small JSON and archived-source files without
reading any CSV or ZIP payload. The compatibility check on 2026-11-04 verified the
real L120-FIT four-case evidence, 65 compiled dependencies, U1M inheritance, and
rejection of package/summary/evaluator tampering and invalid inherited samples.

Disk planning at 14:32 UTC: free space was 36,969,385,984 bytes. One U500M output
needs approximately 20.07 GB and M100M approximately 4 GB. A subsequent C1B output
needs approximately 39.53 GB, so it requires additional capacity. The prepared
Q64 C1B retention plan is not an execution authorization; preserve its raw output
until root explicitly authorizes cleanup and the exact saved stat still matches.
The frozen DIRECT C1B prediction remains the protected rowwise reference.
