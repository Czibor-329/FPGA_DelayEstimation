# Frozen L120 winner release evidence

The frozen winner is valid for the registered model assets and C reconstruction.
Architecture fingerprints alone do not bind external model files. The release
chain therefore checks all 22 asset SHA-256 values and sizes against the old
L120-FIT package, the generation record, the historical full winner audit and
both PGO manifests. It also reads the small archived source packages: all old
compiled dependencies must be identical except the two explicitly reviewed
macro insertions. Removing those insertions must recover the old source exactly.

The historical audit checked all 7,188,480 winner bytes and ordinary minima,
629,544 prototype queries and a synthetic negative branch. The new codec audit
checks both decoding paths against every frozen byte plus 23 rejection cases.
The new constructor does **not** repeat the closure enumeration; its reported
`minimum_checks` is zero. This is inherited fixed-model evidence, not a claim
about arbitrary replacement assets.

After packaging and the four development inputs have completed, run:

```text
wsl -e python3 tools/audit_frozen_winner_release.py --provenance build/release-provenance/l120-fit-winner/provenance.json --native-manifest build/eval/l120-fit-winner-native-development-v2/manifest.json --output build/release-provenance/l120-fit-winner/frozen-winner-chain-native.json
```

The tool refuses to replace evidence. It reads only bounded JSON/source files
and source archives, never model assets, submission ZIPs, binaries, raw winner
data or CSVs. Payload identities are inherited from completed packaging/audit
records; their hashes are not freshly recomputed by this tool. Input evidence
is checked again before writing the result.

The initial native directory was rejected before inference because extraction
was unfinished; `v2` is the completed four-input run. Its U1M result can be reused
by the campaign reporter using `--native-from-expected`; no U1M repeat is needed.
The four exposed development inputs do not substitute for full U500M, M100M or
C1B. F62-200K belongs to M100M. Local CPU is reported as CPU only; platform time
and composite scores remain null until the corresponding platform evidence is
available. A single run supplies no repeated-run consistency or variance claim.
