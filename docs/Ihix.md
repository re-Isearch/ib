# Ihix: inspecting IB-backed Schmate vector indexes

**Ihix** is a small, read-only diagnostic utility for Schmate's HNSW
indexes as used by **IB / CoreQuarry**. Its purpose is to show which
vector labels correspond to which original IB fields and, on request,
retrieve the complete source field through IB.

It is **not** a vector search command, an HNSW graph validator, or a
replacement for `Isearch`. For a graph-free `.hare` namespace, see
[Ihare](Ihare.md). Both inspectors share the OBN/source diagnostic path.

The same implementation is available through two entry points:

```sh
Ihix <path/to/index.hix> [options]
Ihix <IB-database> <path/to/index.hix> [options]
quarry hix <path/to/index.hix> [options]
quarry hix <IB-database> <path/to/index.hix> [options]
```

The `Ihix` executable is only a thin wrapper. `quarry hix` calls the
same `_Ihix_main()` routine compiled into IB's `ibApps` library.

## Quick start

After indexing a database that contains a vector field, locate its
`.hix` file. For example, when a database has stem
`/tmp/TEST/TEST`:

```sh
ls /tmp/TEST/*.hix
# One possible result: /tmp/TEST/TEST.006.hix

# One-argument convenience form (recommended for conventional IB field HIX):
# the existing /tmp/TEST/TEST.006 field backing file proves the naming.
Ihix /tmp/TEST/TEST.006.hix

# Inspect the IB source associated with one HNSW vector label.
Ihix /tmp/TEST/TEST.006.hix --label 0

# Read the versioned HIX header only. Does not require the field
# backing file, OBN sidecar, or even an openable IB database.
Ihix /tmp/TEST/TEST.006.hix --header-only

# Or select the same logical IB source by field coordinates.
Ihix /tmp/TEST /tmp/TEST/TEST.006.hix --sid 59 --span 21003

# The CoreQuarry subcommand is equivalent.
quarry hix /tmp/TEST/TEST.006.hix --label 2

# The explicit database + HIX form still works, including when
# the field backing file is missing or the HIX has no field suffix:
Ihix /tmp/TEST /tmp/TEST/TEST.006.hix --label 0
```

The filename `TEST.006.hix` is an example, **not** a fixed naming rule
for all databases and fields. Use an actual `.hix` found alongside
your database's index files. The corresponding `.obn` must exist
under the same basename (`TEST.006.obn` in this example).

### Automatic database inference

For a single `.hix` argument, Ihix recognizes the IB field-name
convention used by `IDB::ComposeDbFn(field_id)`. It removes the
`.hix` extension and checks that the remaining name ends in a
three-character field suffix: one decimal digit followed by two
lowercase base-36 digits (`0-9`, `a-z`). The **extensionless field
backing file must exist as a regular file** before the database is
inferred.

For example:

```text
/tmp/TEST/TEST.006.hix  -> supplied HNSW index
/tmp/TEST/TEST.006      -> required field backing file
/tmp/TEST/TEST          -> inferred IB database stem
```

IB also accepts `/tmp/TEST` for this conventional database layout.
Ihix chooses the **explicit stem** `/tmp/TEST/TEST`, which also handles
databases whose directory and basename differ. The inferred database
is printed in the diagnostic output so this decision is visible.

**Exception: `--header-only` skips database inference entirely.**
It needs only the supplied HIX and can inspect a metadata prefix even
when the extensionless field backing file and `.obn` are missing.

This is a convenience based on **file naming and presence**, not a
guarantee that the HIX/OBN contents belong to that IB database.
If the field suffix is absent/unrecognized, or the backing file is
missing, use the two-positional-argument form and supply the database
explicitly. Ihix does not silently derive the database from an
arbitrary directory or guess which physical database owns a HIX.

A typical listing is:

```text
HIX: "/tmp/TEST/TEST.006.hix"
OBN: "/tmp/TEST/TEST.006.obn"
IB database (inferred): /tmp/TEST/TEST
Entries: 14, logical sources (SID,span): 1
  sid=59 span=21003 chunks=14 first-label=0
```

This means **14 indexed vector entries**, all belonging to **one
original IB field**. It does *not* mean there are 14 separate
sentences or 14 separate source records.

Adding `--label 0` or `--label 2` selects that same source:

```text
Selected: sid=59 span=21003 chunk-labels=14 bytes=21004
IB peer field: DOC\PASSAGE [59,21062]
Content: The special-field searches ...
```

The default content preview is limited to 1024 bytes; the actual
field may be much longer.

## Inspect the saved HIX header

Every normal `Ihix` invocation now reads and reports the **versioned
Schmate HIX metadata prefix** before listing `.obn` entries. To inspect
only that prefix:

```sh
Ihix /tmp/TEST/TEST.006.hix --header-only
quarry hix /tmp/TEST/TEST.006.hix --header-only
```

These forms require **only the HIX file**, not a database argument,
extensionless field file, `.obn` sidecar, or embedding model. They do
not open IB or load any HNSW graph.

The output includes the stored model identifier, full embedding
dimension, distance metric, normalization flag, **vector storage
type**, quantization mode, optimization mode, whether a quantizer
was fitted, rescoring, the Matryoshka dimension, and the saved
`M`, `ef_construction`, `ef_search`, and maximum element capacity.
It validates the HIX magic and supported metadata versions (`v2`,
`v3`, `v4`); unknown enumerated values and truncated headers are
rejected. The current Schmate writer uses v4. The inspector reads the
same metadata prefix in these three versions, but interprets optimization
IDs according to the stored version, not the current enum's spelling.

| Stored optimization ID | HIX v2 | HIX v3 | HIX v4 |
|---:|---|---|---|
| 0–4 | pass/standard/better/centroid/rotational | same | same |
| 5 | RaBitQ (legacy residual-binary) | legacy residual-binary | RaBitQ |
| 6 | RaBitQEx (legacy residual-binary extended) | legacy residual-binary extended | ResidualBin |
| 7 | unsupported | RaBitQ | ResidualBinEx |
| 8 | unsupported | unsupported | RaBitQCentroid |
| 9 | unsupported | unsupported | RaBitQEx |

Historical metadata inspection does **not** make an old index loadable by
the current graph reader. Schmate requires reindexing incompatible
formats. Ihix neither loads nor converts graph payloads. The version
mapping follows Schmate's v2 serializer (commit `92a2cbf`), v3 mode IDs
before the v4 remap (`e3b4dcb`), the v4 remap (`b984ff0`), and the
current v4 codes in `include/hnswlib/quantized.h`.

**The `Index-side normalization` flag is not an embedding-norm measurement.**
It describes whether Schmate's `UnifiedIndex` applies its own
L2-normalization pass when adding/searching vectors. The inspector
also prints `Upstream vector norms: not recorded in HIX`: the
serialized header cannot tell whether the embeddings that arrived at
Schmate were already unit-normalized.

Schmate supports **more than one embedding provider**:

- **`SBertGGML` via re-Isearch's `bert.cpp`:** the current
  `bert_forward_batch()` L2-normalizes each nonzero embedding before
  returning it. For this path, `Metric: IP` and
  `Index-side normalization: no` can still represent cosine-equivalent
  similarity because the vectors were normalized upstream.
- **`LlamaEmbedder` via `llama.cpp`:** Schmate's wrapper copies the
  output of `llama_get_embeddings_seq()` (or
  `llama_get_embeddings()`) without an explicit normalization pass.
  Whether the upstream output is unit-length depends on the external
  version, model, and embedding configuration. No universal guarantee
  should be inferred.
- **Pre-encoded or other externally supplied vectors:** normalization
  belongs to the caller unless explicitly handled by the index.

In the current `UnifiedIndex` implementation, **`Metric::Cosine`**
enables Schmate's own normalization of both inserted and query
vectors. **`Metric::IP`** does not: it preserves vector magnitudes,
which may be intentional for true inner-product retrieval. The two
metrics are equivalent only when the vectors compared have unit norms.
Do not silently re-label an IP index as cosine, assume `llama.cpp`
always normalizes, or change the normalization policy of an existing
index without assessing whether it requires re-embedding and rebuilding.

The HIX header stores the index-side flag but **not** upstream norms,
embedder implementation/version, output pooling details, or a full
normalization provenance record. A future compatibility check must
treat those as separate concerns.

**Model identifier is not a model checksum.** The header does not prove
that a particular GGUF file has the same weights, tokenizer, pooling,
or preprocessing profile used to create the vectors. Also, `INT8`
vector storage with `NONE` quantization and `pass` optimization
can be a legitimate pass-through configuration. Model-weight
quantization and vector storage are separate concepts. This output
is diagnostic metadata, **not yet a compatibility certification**.

The saved capacity is the capacity recorded when the HIX was written;
it is not a count of the graph's live, deleted, or currently usable
vectors. This initial inspector reads no HNSW graph payload.

## Arguments and options

| Argument or option | Meaning |
| --- | --- |
| `<IB-database>` | Optional in the one-`.hix` form, otherwise required. Physical IB database to use when resolving source content (for example `/tmp/TEST` or `/tmp/TEST/TEST`). The current inspector supports **one physical database**, not a virtual collection containing multiple physical databases. |
| `<index.hix>` | Path to the HNSW index file. For normal offset/source inspection, the one-positional-argument form infers the IB database from the recognized field suffix and existing extensionless backing file; otherwise supply the database explicitly. `--header-only` needs no database inference or sidecars. |
| `--list N` | List up to `N` logical sources ordered by `(SID, span)`. Default: `12`. `--list 0` suppresses the listing. |
| `--label N` | Find vector label `N` in the offset file, then retrieve the **complete IB field** associated with that label. |
| `--sid N` | Retrieve an IB field by its source ID / global pointer. If multiple field spans have the same SID, the inspector requires `--span` or a label instead. |
| `--span N` | The field span recorded in the offset entry. Only valid together with `--sid`. |
| `--preview N` | Limit the printed content preview to `N` bytes. Default: `1024`. Nonprinting bytes are shown with escapes where supported. |
| `--raw` | Write the **entire selected field** without content escaping or truncation, **after the normal diagnostic lines**. Requires `--label` or `--sid`. |
| `--header-only` | Read the v2/v3/v4 HIX metadata prefix only. Does not require the field backing file, `.obn`, or IB database. Cannot be combined with `--label`, `--sid`, `--span`, or `--raw`. |
| `--help` | Print concise command-line help; `quarry hix help` is also supported. |

`--label` and `--sid` are alternative selection methods; they cannot
be combined. If neither is specified, the inspector reports HIX header
metadata and `.obn` source mappings and does **not** open IB to
retrieve a field. With `--header-only`, it reports only HIX metadata.

**Caution for `--raw`:** its bytes are emitted to standard output
*after* the `HIX`, `OBN`, `Entries`, `Selected`, and possible
`IB peer field` lines. It is **not** currently a pure byte-stream
export suitable for direct redirection to a source file. In particular,
an IB field might contain arbitrary octets rather than text.

## What are a label, SID, and span?

IB fields and HNSW vectors have different identities:

```text
One original IB field (SID=59, span=21003)
       |
       +-- HNSW label 0   : chunk embedding
       +-- HNSW label 1   : chunk embedding
       +-- HNSW label 2   : chunk embedding
       ...
       +-- HNSW label 13  : chunk embedding
       |
       +-- get_source(59, all matching chunks)
                 |
                 +-- IB GetPeerContent(field) -> complete original field
```

- **Label** is the identifier of an individual HNSW vector. It is
  *not* an IB record ID or global pointer.
- **SID** is the IB source global pointer (GP) for the start of the field.
- **Span** is the stored distance from the field's start GP to its
  inclusive end GP. The logical source is identified by the pair
  **`(SID, span)`**, because IB may have multiple or overlapping
  fields sharing a start GP.
- **Chunks** counts vector labels belonging to that same logical
  field. Chunk boundaries are an embedding/indexing concern; they are
  **not** the boundaries of the content returned by IB.

IB field coordinates are **inclusive**. For the example above:

```text
start       = 59
end         = start + span = 59 + 21003 = 21062
field bytes = end - start + 1 = 21004
```

Thus `span=21003` and `bytes=21004` are consistent; they are not an
off-by-one error.

The inspector groups all matching offsets by `(SID, span)` and
calls the sentence-store bridge's `get_source()` once for the
selected group. The bridge obtains the complete source with a single
`GetPeerContent()` call. Selecting different chunk labels belonging
to that group therefore displays the **same complete original field**,
rather than concatenating overlapping chunks.

This is why a long IB `DOC\PASSAGE` may have many embeddings but still
be presented as one coherent passage in `Isearch`.

## Read-only behavior and present limitations

The current inspector intentionally does only a few things:

1. Verify that the supplied `.hix` path names a nonempty regular file
   and decode the **versioned metadata header** without loading a graph.
2. Unless `--header-only` was requested, open the corresponding `.obn`
   **read-only**, validate its offset format, and enumerate populated
   offset entries.
3. If a source is selected, open the specified IB database for searching,
   pass its database context to the `SentenceStore` bridge, and fetch
   the complete field.
4. Optionally show IB's best-effort peer field name and coordinates.
   Overlapping IB structures can make a peer-field name ambiguous.

It **does not** load or parse the HNSW graph, verify that each label
actually exists in the HIX, decode vectors, verify a model's weights
or tokenizer, or perform semantic search. It requires no embedding
model and does not create a `sentences.txt`: IB remains the
source-of-truth for field content.

The current implementation does **not** prove that an arbitrary
`.hix`/`.obn` pair belongs to the supplied IB database. Use the
correct physical database and sidecars together. Inspection is best
done against a completed, stable index, not while another process is
actively rewriting its sidecars.

On normal paths it does not create, truncate, repair, or save index
sidecars. Source retrieval delegates to IB's search-mode database
reader.

## Builds without vector support

`Ihix` and `quarry hix` are available in IB/CoreQuarry builds
regardless of the compile-time vector option. Without
`VECTOR_INDEX`, the entry point is intentionally a **no-op**:

```text
Ihix: VECTOR_INDEX is disabled in this IB/CoreQuarry build; the HIX inspector is unavailable (no action taken).
```

It does not attempt to open a database or any HIX/OBN files, and
returns successfully after printing the message. There is no
Schmate dependency in this branch of the implementation.

The CMake option is `BUILD_VECTOR_INDEX`; it enables the compile-time
`VECTOR_INDEX` definition. Vector-enabled compilation requires a
compatible Schmate build, including the `SentenceStore::get_source()`
and read-only `OffsetFile` interfaces.

## Troubleshooting

**“Unsupported HIX metadata version” or “Invalid HIX magic”** —
the file does not use a supported Schmate HIX v2/v3/v4 metadata prefix.
The inspector does not attempt migration or a best-effort graph load.

**“Truncated HIX metadata”** — the versioned prefix is incomplete.
This can be diagnosed using `--header-only` without any IB sidecars.

**“HIX is missing, empty, or unreadable”** — check the full `.hix`
path. The inspector takes a *filename*, not a field name or database
name by itself.

**“Cannot infer an IB database”** — the one-argument form needs a
recognized `.xyz.hix` field name and the matching extensionless
`.xyz` backing file. Check both, or use
`Ihix <IB-database> <index.hix>` explicitly. The field suffix uses
a decimal first digit and lowercase base-36 trailing digits.

**“Missing OBN sidecar”** — the exact same basename with extension
`.obn` must exist. HIX alone is insufficient to map vector labels
back to IB source coordinates.

**“Requested source not present in the OBN”** — the label or
`(SID, span)` you requested has no populated offset entry in this
sidecar. Start with `--list` or the default summary.

**“SID refers to multiple field spans”** — IB permits overlapping
or nested fields with the same starting GP; add `--span N` or select
a vector label.

**“This inspector requires a single physical IB database”** —
select the relevant physical database rather than a multi-database
virtual collection.

**Unexpected content or an unknown peer field** — confirm that the
database and sidecar correspond. The inspector currently does not
cross-validate their provenance.

## Source and related documentation

- Implementation: `src/ihix_main.cxx`; wrappers: `src/Ihix.c` and
  `src/quarry.c`.
- Integration: Schmate's `SentenceStore` and IB-backed
  `ReIsearchSentenceStore` adapter.
- [Evidence and display in IB](Evidence.md) explains how IB selects
  structural evidence and the surrounding content presented by search.
