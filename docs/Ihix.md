# Ihix: inspecting IB-backed Schmate vector indexes

**Ihix** is a small, read-only diagnostic utility for Schmate's HNSW
indexes as used by **IB / CoreQuarry**. Its purpose is to show which
vector labels correspond to which original IB fields and, on request,
retrieve the complete source field through IB.

It is **not** a vector search command, an HNSW graph validator, or a
replacement for \`Isearch\`.

The same implementation is available through two entry points:

\`\`\`sh
Ihix <IB-database> <path/to/index.hix> [options]
quarry hix <IB-database> <path/to/index.hix> [options]
\`\`\`

The \`Ihix\` executable is only a thin wrapper. \`quarry hix\` calls the
same \`_Ihix_main()\` routine compiled into IB's \`ibApps\` library.

## Quick start

After indexing a database that contains a vector field, locate its
\`.hix\` file. For example, when a database has stem
\`/tmp/TEST/TEST\`:

\`\`\`sh
ls /tmp/TEST/*.hix
# One possible result: /tmp/TEST/TEST.006.hix

# Summarize the matching offset sidecar.
Ihix /tmp/TEST /tmp/TEST/TEST.006.hix

# Inspect the IB source associated with one HNSW vector label.
Ihix /tmp/TEST /tmp/TEST/TEST.006.hix --label 0

# Or select the same logical IB source by field coordinates.
Ihix /tmp/TEST /tmp/TEST/TEST.006.hix --sid 59 --span 21003

# The CoreQuarry subcommand is equivalent.
quarry hix /tmp/TEST /tmp/TEST/TEST.006.hix --label 2
\`\`\`

The filename \`TEST.006.hix\` is an example, **not** a fixed naming rule
for all databases and fields. Use an actual \`.hix\` found alongside
your database's index files. The corresponding \`.obn\` must exist
under the same basename (\`TEST.006.obn\` in this example).

A typical listing is:

\`\`\`text
HIX: "/tmp/TEST/TEST.006.hix"
OBN: "/tmp/TEST/TEST.006.obn"
Entries: 14, logical sources (SID,span): 1
  sid=59 span=21003 chunks=14 first-label=0
\`\`\`

This means **14 indexed vector entries**, all belonging to **one
original IB field**. It does *not* mean there are 14 separate
sentences or 14 separate source records.

Adding \`--label 0\` or \`--label 2\` selects that same source:

\`\`\`text
Selected: sid=59 span=21003 chunk-labels=14 bytes=21004
IB peer field: DOC\PASSAGE [59,21062]
Content: The special-field searches ...
\`\`\`

The default content preview is limited to 1024 bytes; the actual
field may be much longer.

## Arguments and options

| Argument or option | Meaning |
| --- | --- |
| \`<IB-database>\` | Physical IB database to use when resolving source content (for example \`/tmp/TEST\`). The current inspector supports **one physical database**, not a virtual collection containing multiple physical databases. |
| \`<index.hix>\` | Explicit path to the HNSW index file. The inspector derives the companion \`.obn\` path by replacing \`.hix\` with \`.obn\`. |
| \`--list N\` | List up to \`N\` logical sources ordered by \`(SID, span)\`. Default: \`12\`. \`--list 0\` suppresses the listing. |
| \`--label N\` | Find vector label \`N\` in the offset file, then retrieve the **complete IB field** associated with that label. |
| \`--sid N\` | Retrieve an IB field by its source ID / global pointer. If multiple field spans have the same SID, the inspector requires \`--span\` or a label instead. |
| \`--span N\` | The field span recorded in the offset entry. Only valid together with \`--sid\`. |
| \`--preview N\` | Limit the printed content preview to \`N\` bytes. Default: \`1024\`. Nonprinting bytes are shown with escapes where supported. |
| \`--raw\` | Write the **entire selected field** without content escaping or truncation, **after the normal diagnostic lines**. Requires \`--label\` or \`--sid\`. |
| \`--help\` | Print concise command-line help; \`quarry hix help\` is also supported. |

\`--label\` and \`--sid\` are alternative selection methods; they cannot
be combined. If neither is specified, the inspector only lists metadata
and does **not** open IB to retrieve a field.

**Caution for \`--raw\`:** its bytes are emitted to standard output
*after* the \`HIX\`, \`OBN\`, \`Entries\`, \`Selected\`, and possible
\`IB peer field\` lines. It is **not** currently a pure byte-stream
export suitable for direct redirection to a source file. In particular,
an IB field might contain arbitrary octets rather than text.

## What are a label, SID, and span?

IB fields and HNSW vectors have different identities:

\`\`\`text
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
\`\`\`

- **Label** is the identifier of an individual HNSW vector. It is
  *not* an IB record ID or global pointer.
- **SID** is the IB source global pointer (GP) for the start of the field.
- **Span** is the stored distance from the field's start GP to its
  inclusive end GP. The logical source is identified by the pair
  **\`(SID, span)\`**, because IB may have multiple or overlapping
  fields sharing a start GP.
- **Chunks** counts vector labels belonging to that same logical
  field. Chunk boundaries are an embedding/indexing concern; they are
  **not** the boundaries of the content returned by IB.

IB field coordinates are **inclusive**. For the example above:

\`\`\`text
start       = 59
end         = start + span = 59 + 21003 = 21062
field bytes = end - start + 1 = 21004
\`\`\`

Thus \`span=21003\` and \`bytes=21004\` are consistent; they are not an
off-by-one error.

The inspector groups all matching offsets by \`(SID, span)\` and
calls the sentence-store bridge's \`get_source()\` once for the
selected group. The bridge obtains the complete source with a single
\`GetPeerContent()\` call. Selecting different chunk labels belonging
to that group therefore displays the **same complete original field**,
rather than concatenating overlapping chunks.

This is why a long IB \`DOC\PASSAGE\` may have many embeddings but still
be presented as one coherent passage in \`Isearch\`.

## Read-only behavior and present limitations

The current inspector intentionally does only a few things:

1. Verify that the supplied \`.hix\` path names a nonempty regular file.
2. Open the corresponding \`.obn\` **read-only**, validate its offset
   format, and enumerate populated offset entries.
3. If a source is selected, open the specified IB database for searching,
   pass its database context to the \`SentenceStore\` bridge, and fetch
   the complete field.
4. Optionally show IB's best-effort peer field name and coordinates.
   Overlapping IB structures can make a peer-field name ambiguous.

It **does not** load or parse the HNSW graph, verify that each label
actually exists in the HIX, inspect vectors, check model identity or
embedding dimensions, or perform semantic search. It requires no
embedding model and does not create a \`sentences.txt\`: IB remains
the source-of-truth for field content.

The current implementation does **not** prove that an arbitrary
\`.hix\`/\`.obn\` pair belongs to the supplied IB database. Use the
correct physical database and sidecars together. Inspection is best
done against a completed, stable index, not while another process is
actively rewriting its sidecars.

On normal paths it does not create, truncate, repair, or save index
sidecars. Source retrieval delegates to IB's search-mode database
reader.

## Builds without vector support

\`Ihix\` and \`quarry hix\` are available in IB/CoreQuarry builds
regardless of the compile-time vector option. Without
\`VECTOR_INDEX\`, the entry point is intentionally a **no-op**:

\`\`\`text
Ihix: VECTOR_INDEX is disabled in this IB/CoreQuarry build; the HIX inspector is unavailable (no action taken).
\`\`\`

It does not attempt to open a database or any HIX/OBN files, and
returns successfully after printing the message. There is no
Schmate dependency in this branch of the implementation.

The CMake option is \`BUILD_VECTOR_INDEX\`; it enables the compile-time
\`VECTOR_INDEX\` definition. Vector-enabled compilation requires a
compatible Schmate build, including the \`SentenceStore::get_source()\`
and read-only \`OffsetFile\` interfaces.

## Troubleshooting

**“HIX is missing, empty, or unreadable”** — check the full \`.hix\`
path. The inspector takes a *filename*, not a field name or database
name by itself.

**“Missing OBN sidecar”** — the exact same basename with extension
\`.obn\` must exist. HIX alone is insufficient to map vector labels
back to IB source coordinates.

**“Requested source not present in the OBN”** — the label or
\`(SID, span)\` you requested has no populated offset entry in this
sidecar. Start with \`--list\` or the default summary.

**“SID refers to multiple field spans”** — IB permits overlapping
or nested fields with the same starting GP; add \`--span N\` or select
a vector label.

**“This inspector requires a single physical IB database”** —
select the relevant physical database rather than a multi-database
virtual collection.

**Unexpected content or an unknown peer field** — confirm that the
database and sidecar correspond. The inspector currently does not
cross-validate their provenance.

## Source and related documentation

- Implementation: \`src/ihix_main.cxx\`; wrappers: \`src/Ihix.c\` and
  \`src/quarry.c\`.
- Integration: Schmate's \`SentenceStore\` and IB-backed
  \`ReIsearchSentenceStore\` adapter.
- [Evidence and display in IB](Evidence.md) explains how IB selects
  structural evidence and the surrounding content presented by search.
