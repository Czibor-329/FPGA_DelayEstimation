# Candidate asset encoding: evaluation and release contract

This is a static plan prepared on 2026-11-05. No encoder, compiler, estimator,
scorer, large-file hash, deletion or automatic task was started for this review.
The frozen W package and its evidence remain unchanged.

## Current constraints

`tools/package.py` replaces only `bin/estimate` and copies the baseline ZIP's
compressed asset records verbatim. `tools/package_pgo_release.py` additionally
requires the old member set and every old compressed asset record to match,
and takes asset files from `runtime/assets`. It cannot release changed assets.

`tools/build_pgo.py` also hashes and trains against `runtime/assets` directly.
A new decoder trained against those old bytes would not prove that the new
encoded assets are the ones used in PGO. Candidate asset selection must be an
explicit, recorded input to a new builder/versioned path, with source and asset
identities checked at both ends. Preserve the old tools and evidence contracts.

`tools/evaluate.py` already accepts an explicit asset directory and checks its
complete tree against the selected ZIP. Native invocation requires exactly
`binary.parent/assets`. Its payload set is dynamic, not hardcoded to 22 files.
The campaign reporter similarly derives the asset set from extraction evidence;
its cross-summary, ZIP, PGO and native validation bindings should remain intact.
Do not weaken these checks to admit a codec candidate.

The frozen-winner binder is intentionally stricter: it requires the original
22 encoded asset hashes. A changed encoding needs a **new semantic identity
proof**, not an exception that pretends those file hashes are unchanged.

## Minimal new evidence

1. Register a fresh candidate asset directory, original asset identities, codec
   source commit, deterministic parameters, format/version, dimensions, types,
   byte order, encoded lengths/hashes and expected decoded lengths/hashes. Never
   overwrite `runtime/assets` or any released extraction directory.
2. Demonstrate complete lossless equivalence. If the encoding wraps an existing
   asset, decode and independently hash all original bytes. If it changes the
   internal representation, compare every reconstructed semantic table value
   with the old decoder, including padding, escape values, ordering and guards.
   Sample prediction equality alone is insufficient for a lossless claim.
3. Test truncation, excess/trailing data, corruption, malformed dimensions and
   overflow. Bound allocation and decoding memory. Preserve single-threaded
   operation; avoid a second complete decoded table in memory.
4. Build and train PGO using the candidate assets. Record that selected asset
   tree, the generator and decoder dependencies, compiler/library identities,
   commands and profile hashes. A fresh source snapshot must exactly match the
   compiled sources; no claim of a bit-identical rebuild without doing one.
5. Package with a new explicit asset-manifest entry point. Require the exact
   declared payload set, content hashes, ZIP CRC, safe paths, no symlinks or
   duplicate names, executable `bin/estimate`, and the 100 MiB (104,857,600-byte)
   cap. Unchanged compressed records may be reused; changed ones must be newly
   produced and verified. Extract to a fresh directory and bind its contents.
6. Run each genuinely new binary/input once under the existing strict native
   evaluator, after root schedules the window. Use existing independent expected
   outputs for lossless correctness; preserve real output I/O, resource checks,
   complete output identity and strict scorer results. Reuse already completed
   input runs instead of introducing repeats. Only the same final package's
   full U500M/M100M/C1B evidence supports its local campaign report.

For the precomputed L120 winners, separately show that the new decoder produces
exactly the same C values used by the historical closure/winner audit. Then a
new binder can connect the old semantic identity to the new encoded asset tree,
current decoder source and package. Keep the existing binder and historical
generation records immutable; they remain valid only for their registered
physical assets and code.

## Resource and disk budget

At this review D: had approximately 7.884 GB free. W's 22 extracted assets total
699,002,717 bytes. A new U100M output needs about 4.014 GB, U500M about 20.07 GB,
and C1B about 39.54 GB. Asset generation, old/new extraction and temporary files
need additional space; check the planned peak before starting a run.

W's observed peak RSS is 1,829,527,552 bytes, leaving only 170,472,448 bytes below
the conservative 2,000,000,000-byte limit. A new full-size temporary decode buffer
can exceed this margin even when the final model is unchanged. Its ZIP is
99,981,126 bytes, leaving 4,876,474 bytes (about 4.65 MiB) of package margin under the 100 MiB cap.

`build/campaign/asset-codec-storage-plan-20261105.json` records stat-only
reclamation candidates: old Q64 U500M and old FIT/L120-FIT U100M derived outputs.
They are **not authorized for deletion**. Preserve all W complete raw outputs,
DIRECT C1B and frozen M100M references, original data, ZIPs, model/source and
strict-score evidence. Any later cleanup requires a fresh exact-stat/path and
reference check, authorization, a receipt before the single-file operation and
a completion receipt explicitly withdrawing current raw retention.

## Platform interpretation

The two newly visible tasks per old package give CPU means of 15.086 seconds
for FIT and 15.995 seconds for L120-FIT. These are partial 100M observations,
not complete five-task means or controlled paired timings. Their literal log
timestamps have no supplied timezone. They do not yield a 1B time score or
composite score. W is user-confirmed submitted to the 100M entry and awaiting
results; no platform task ID or submission timestamp is inferred.
