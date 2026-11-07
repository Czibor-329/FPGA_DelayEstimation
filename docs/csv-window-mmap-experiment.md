# W bounded mapped input

The single registered change is `CSV_IO_WINDOW_MMAP`: regular input files are
read through 8 MiB windows. The existing parser, normalization, model, writer,
assets and W flags remain unchanged. Other runtime experiments stay disabled.
Nonregular files retain the buffered reader. Mapping failure for a regular file
is an explicit error; inputs must remain immutable for the process lifetime.

Each remap starts at the current row's file offset, with page-aligned prefix.
No remap occurs while a prior returned row is live. Fast reads require 64 actual
remaining bytes. The original 8 MiB buffer is retained. One mapping is normally
live, with at most two windows briefly coexisting during remapping; native peak
RSS must independently remain below 2,000,000,000 bytes. A mapped read's page
fault and IO costs remain in full process CPU; absence of `fread` is not zero IO.

The first sanitizer fixture passed its 64 configurations, but independent review
found a missing exact-capacity final-line case. The reader was corrected to
preserve the original oversized-line rejection. The second sanitizer run in
`build/experiments/csv-window-mmap-audit-v2` passed 64 configurations, 979,020
row/text comparisons, four oversized/exact-capacity cases and two pipe cases.
It covers LF, CRLF, third columns, whitespace, page and window boundaries, empty
data, short final rows and missing final LF. v1 is not proof of the corrected code.

Fresh PGO uses the same U1M request and public training inputs. Package, native
U100M output equality with W, RSS and single-thread limits must pass before any
promotion. Each binary/input is executed once. If U100M is slower, preserve the
negative result and stop this candidate; no window-size or mmap-hint sweep.
If it passes, validate the same ZIP on U500M, C1B and M100M. Local estimates are
decision aids under the user's November 5 update, not actual platform scores.
