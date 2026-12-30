# Ihare: inspect a graph-free IB vector namespace

`Ihare` and `quarry hare` are equivalent read-only diagnostics for
Schmate's `.hare` directory. They complement [Ihix](Ihix.md), which
reports the HNSW-specific metadata in a `.hix` file. Both use the same
source coordinate inspection and explicit IB peer-content retrieval.

```sh
Ihare /tmp/JUNK.006.hare
Ihare /tmp/JUNK.006.hare --header-only
Ihare /tmp/JUNK.006.hare --segments 30
quarry hare /tmp/JUNK.006.hare --audit-metadata
```

By default Ihare reads the checksum-validated `active.hman` manifest,
creation `config.bin` (when present) and append-only policy marker.
It reports the numerical generation, dimension, squared-L2 codec,
residual bits, transform seed, packed payload bytes per row, model ID
and saved search policy, active segment count and physical committed
rows, and a bounded segment listing. It also reports observed pending
queue filenames as a count. The default does **not** open IB, OBN,
vector payloads, embedding models or numerical mappings.

`--header-only` omits individual segment lines. `--audit-metadata`
explicitly visits the immutable active offset companions using Schmate's
own visitor, checking each companion's row count, checksum and saved
numerical identity against the manifest. It never opens the numerical
file: it does not establish that the referenced numerical file exists
or that its contents match the saved checksum. A plain summary validates
the manifest alone, not the presence or integrity of every referenced
bundle. Neither mode performs numerical search.

## Inspect source coordinates on demand

With writers stopped, request the current source slot metadata:

```sh
Ihare /tmp/JUNK.006.hare --sources
Ihare /tmp/JUNK.006.hare --list 30
Ihare /tmp/JUNK.006.hare --label 0
Ihare /tmp/JUNK.006.hare --sid 59 --span 21003
Ihare /tmp/JUNK /tmp/JUNK.006.hare --label 0 --preview 2048
quarry hare /tmp/JUNK.006.hare --label 0 --raw
```

The `.obn` sidecar is `/tmp/JUNK.006.obn`. The source diagnostic
groups populated OBN entries by their original IB (SID, span).
With `--label` or `--sid`, it opens IB in search-only mode and
retrieves the complete logical source once through the same
`SentenceStore` peer-content bridge used by Ihix. A single positional
argument infers the database only when requesting source content,
using the existing conservative field backing file check. Otherwise
pass the database explicitly. Listing OBN coordinates does not
require opening IB.

**Keep writers stopped for source inspection.** An OBN slot is not a
permanent numerical row identifier: mutable namespaces can recycle
slots, and old physical rows remain in published segments until
retired. The manifest's physical committed row count is therefore
not the number of currently searchable rows or distinct IB records.
The observed pending queue artifact count is not a pending row count;
a queue may overlap already committed data. The manifest and a
separate directory/OBN observation are not a joint source transaction.
Ihare does not evaluate MDT deletions, construct visibility masks,
repair/recover queues, or change retention policy. The source policy
marker is inspected read-only, not a full revision/lock audit.

The model identifier is not an exact weight checksum. Legacy HARE
roots lacking creation metadata report an unknown model rather than
guessing it from current defaults. A present incompatible creation
config or malformed manifest is an error.

## Build

Ihare is built alongside Ihix, and the same `_Ihare_main` entry
point is available through quarry. The integrated build needs
`BUILD_VECTOR_INDEX` and the existing Schmate `hare_manifest` target,
currently provided by `SCHMATE_BUILD_ENERGY_TESTS=ON` on supported
POSIX builds. The manifest API uses C++20. No independent HARE
format reader is introduced. If HARE metadata support is unavailable,
the executable and quarry entry point provide an explicit no-op
diagnostic, as Ihix does in a lexical-only build. An external Schmate
library without the integrated manifest target is not currently
sufficient to enable Ihare.

With IB scoring tests enabled, the `ihare` regression serializes
a real manifest and segment and exercises metadata-only inspection,
source grouping, append-only marker and error handling without a
model. Native execution is pending.
