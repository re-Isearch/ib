# PEER/SIBLING field policies and Iutil recipes

PEER compares positional hits in the context of their containing structural
field (for example a paragraph, description, or claim). By default, an
unqualified PEER check can inspect **every** field in a physical index's
Document Field Definition Table (DFDT). A heavily structured index may have
hundreds of distinct field names, many of which are navigation or metadata.
Searching those field-coordinate tables adds work, and can let metadata act as
an inappropriate shared container.

A **PEER field policy** tells the resolver which DFDT fields are permitted to
act as structural containers. The policy is stored under `[PEER]` in the
physical database's `<database>.ini`. It can be installed from a bundled
recipe with `Iutil`, without reindexing any records.

**Scope:** this setting affects structural `PEER`, `PEERb` and `PEERa`
container resolution, including their bounded `:n` forms. It also affects
`SIBLING` *when its supported compound-expression rewrite produces a PEER
check*. For example `A B AND SIBLING` is rewritten into `A B PEER`.
`A SIBLING` is an identity rewrite and does not impose a new constraint;
unsupported SIBLING expression forms remain unsupported. See the rewrite
logic in `src/squery.cxx`.

### Why SIBLING is useful for compound queries

The interesting case is **a Boolean expression that has several terms or
subexpressions**, where the entire expression must satisfy one structural
relationship. The user can build the logic with familiar `AND` operators
and then append one `SIBLING` rather than having to write a less transparent
chain of `PEER` operators.

For example, consider two conditions, `A AND B` and `C AND D`, that must
hold in a common eligible structural container. The grouping is:

```text
((A AND B) AND (C AND D)) SIBLING
```

As a complete **RPN** expression (including the outer `AND` that combines
the two subexpressions), this is:

```text
A B AND C D AND AND SIBLING
```

The query rewriter flattens the associative `AND` tree and emits:

```text
A B PEER C PEER D PEER
```

This is the advantage of `SIBLING`: the original query stays readable as
Boolean logic plus **one structural requirement**, while execution reuses
the existing PEER operator and the per-index eligible-field policy.

You can also write a **different, useful query** that keeps the two Boolean
subexpressions as operands of one PEER:

```text
A B AND C D AND PEER
```

This means `(A AND B) PEER (C AND D)`. Each `AND` first requires its
two terms in the **record** and carries both terms' hit coordinates
forward; the final PEER needs at least one qualifying cross-group hit pair
in an eligible container. The remaining hits need not all be in the same
container. In contrast, the `SIBLING` rewrite above applies PEER
successively to the **individual terms**, yielding a stronger structural
constraint. These formulations are **not interchangeable**.

The shorter `A B AND SIBLING` becomes `A B PEER`. In strict RPN,
`A B AND C D AND SIBLING` **without the extra outer `AND`** is not
the same compound query: two separate results remain on the stack, so the
expression is malformed.

The rewrite also handles certain `OR` and nested `PEER` expressions,
while treating some completed operands as opaque and rejecting unsupported
operator forms. `SIBLING` is therefore an expression-level rewrite, not
an independently implemented binary proximity operator.

**This is not a general field filter.** It does not remove terms from the
index, change which fields are stored, or restrict ordinary term, `AND`,
or `OR` searches. It only changes the candidate *containers* for relevant
structural PEER checks. It is not a synonym for `WITHIN:<field>` or a way
to exclude a field globally from all queries. For more on structural joins,
see [Bounded PEER searches](PeerSpan.md).

### When this is useful

- **Large schemas:** reduce structural field scans when there are hundreds
  of rarely useful metadata or navigation fields.
- **Cleaner structural matches:** avoid accepting two hits merely because
  they share an excluded metadata container.
- **Different corpora:** select Wikipedia content fields on a Cirrus index,
  and titles, abstracts, claims and descriptions on a patent index.
- **Existing indexes:** adjust the PEER behavior per physical database with
  a small INI/XML recipe rather than rebuilding the index.

## First use

After creating a physical index:

```sh
Iutil -list-templates
Iutil -d WIKI -inject cirrus-wikipedia
Iutil -d WIKI -show-peer
Isearch -d WIKI -rpn quantum physics PEER
```

For US Patent Green Book indexes:

```sh
Iutil -d PATENTS -inject patents
Iutil -d PATENTS -show-peer
Isearch -d PATENTS -rpn risc processor PEER:250
```

`Iutil -d WIKI -show-peer` prints each physical field with a `+`
(eligible) or `-` (ineligible), followed by an eligible/total count and
warnings for inclusion patterns that do not match any field. A small eligible
count can be intentional: the goal is useful *container types*, not a
percentage of all fields.

For example, the Cirrus recipe was exercised against a `WIKI_ALL` index
with **827** DFDT fields. It selected these five:

```text
+ AUXILIARY_TEXT
+ CATEGORY
+ HEADING
+ TEXT
+ TITLE
PEER eligible fields: 5/827
```

All five inclusion patterns matched; a query such as
`Isearch -d WIKI_ALL -show -max 3 free software PEER` returned evidence
in `TEXT`. This is a useful smoke test of both field eligibility and
the real PEER query path, **not** a guarantee that every Cirrus dump exposes
identical field names.

## Bundled example recipes

The bundled example recipes are
[`conf/peer-cirrus-wikipedia.ini`](../conf/peer-cirrus-wikipedia.ini) and
[`conf/peer-uspat-greenbook.ini`](../conf/peer-uspat-greenbook.ini).
They are starting points, not guarantees that every dump has identical field
names. Check your actual schema with `Iutil -d WIKI -vf` and inspect the
resulting eligible/excluded fields with `-show-peer`. Both `-inject` and
`-show-peer` report individual `IncludeFields` patterns that match no
physical DFDT field. An intentional narrow policy is still applied; there
is no arbitrary minimum eligible-field percentage. For example, applying
the Cirrus recipe to a play or patent index may leave only `TITLE` eligible
and report the unmatched Wikipedia-specific patterns.

### `cirrus-wikipedia` — Wikimedia CirrusSearch content/general NDJSON

File: [`conf/peer-cirrus-wikipedia.ini`](../conf/peer-cirrus-wikipedia.ini).

The recipe includes `title`, `text`, `heading*`,
`auxiliary_text*` and `category*`. These identify human-readable
content, headings and category information; the prefix forms permit
name variants such as `HEADING` and `HEADING_...` to match.

It excludes `outgoing_link*`, `external_link*`, `template*`,
`timestamp*`, `namespace*` and `popularity*` so these
navigation/metadata families cannot serve as PEER containers. Exclusions
win if an included and excluded pattern overlap.

This recipe targets Cirrus-style `CIRRUSNDJSON` or `ESBULKNDJSON`
indexes. Some `AUXILIARY_TEXT` values may contain noisy linked text
(including data-URI fragments); the recipe does not clean or reparse source
data. Adjust its selections to your field definitions if needed.

### `patents` — US Patent Green Book (USPAT)

File: [`conf/peer-uspat-greenbook.ini`](../conf/peer-uspat-greenbook.ini).

The recipe includes `PATN-TTL` (patent title) and the families
`ABST-*`, `CLMS-*`, `DETD-*` and `DCLM-*` (abstract,
claims, detailed descriptions and related claim/abstract fields).
It excludes `UREF-*`, `OREF-*`, `FREF-*`, `LREP-*` and
`DRWD-*` (reference, report and drawing-related field families).

These are examples of USPAT field-name families, not a universal patent
schema. Use `Iutil -d PATENTS -vf` to see the actual names before
relying on them.

### Custom INI or XML recipes

The command also accepts a local INI or XML file:

```sh
Iutil -d WIKI -inject /path/to/custom-peer.ini
Iutil -d WIKI -inject /path/to/custom-peer.xml
```

For example, the XML equivalent of a minimal policy is:

```xml
<PEER>
  <IncludeFields>title,text,heading*</IncludeFields>
  <ExcludeFields>timestamp*</ExcludeFields>
</PEER>
```

The bundled recipes only set `[PEER]` fields. A **custom** INI/XML file
can set other registry keys, which `-inject` will also materialize.
Check custom recipes before applying them to a production database.

## INI syntax

```ini
[PEER]
IncludeFields=title,text,heading*,auxiliary_text*
ExcludeFields=metadata*,outgoing_link*
```

- A name without `*` matches an entire DFDT field name.
- A `*` **at the end** matches a field-name prefix (including zero further
  characters). This is not a full glob or regular expression.
- Matching is ASCII case-insensitive.
- `ExcludeFields` always takes precedence over `IncludeFields`.
- If `IncludeFields` is absent, all fields are initially eligible.
- If both keys are absent, behavior is unchanged from legacy unqualified PEER.
- To reset a previous policy, use `IncludeFields=*` and
  `ExcludeFields=<none>`. Empty INI values are ignored by the current parser.

The eligibility mask is compiled against the physical IDB's DFDT and reused
during queries. It is rebuilt if the list of DFDT fields changes. There are
no per-hit string comparisons and no reindexing or persistent cache files.
Each resolver scans only eligible DFDT indices, maintaining the original
cyclic search order from the last-field cursor.

If a restrictive policy is active but no eligible field contains a hit,
unqualified PEER resolves to an **empty container**. It cannot pair even two
identical-offset hits inside an excluded metadata field. The optimized
complete-resolution cache retains this miss behavior. When all DFDT fields
remain eligible, the historical no-container fallback is unchanged.

This applies to **unqualified structural container selection**. The
`PEER:200` / `PEERa:200` / `PEERb:200` operators retain their separate
byte-distance and order checks; the policy narrows only which structural
containers can pass the relationship. `SIBLING` compound-expression rewrites
that produce PEER comparisons use the same policy. An explicitly named field
lookup is not rewritten by this policy. In a VIDB, each physical IDB applies
its own configuration; no global policy is imposed across all components.

## Template application and precedence

Back up a production database's `<database>.ini` before changing its
configuration. The `-inject` operations require a **physical** database,
not an aggregate virtual index. The database contents and field-coordinate
tables are not rewritten, and **no reindexing is required**.

Templates are **recipes**, not live links. The effective registry is written
back to the database's normal INI file immediately after application:

```sh
# Template overrides existing settings:
Iutil -d WIKI -inject cirrus-wikipedia

# Database settings override template defaults:
Iutil -d WIKI -inject-default cirrus-wikipedia
```

The operations are explicit and idempotent at the configuration-value level.
The existing registry loader expands `#include` directives and uses the
**last definition** of a key. `Iutil` applies the template in the requested
order, then serializes the resulting configuration as INI. XML templates are
converted into the same registry representation first so overriding keys
behaves like INI.

An ordinary database append may rewrite the INI again, but the already
materialized PEER values survive. Later changes to a distributed template
**do not** silently change databases that applied an older version. To update
a policy, apply the desired template explicitly again. To roll back, restore
the saved INI or apply a new policy. The generated database INI may be marked
volatile; prefer changing it through an Iutil recipe rather than hand-editing
it during an indexing session.

Applying a template does not change the index's `DbInfo.DateLastModified`
metadata; that timestamp is retained for index data updates. INI remains the
canonical stored format, while XML remains an accepted input format. JSON and
YAML are not required.

## Troubleshooting

**Warnings about unmatched inclusion patterns:** the recipe probably
describes a different schema. For example, applying `cirrus-wikipedia` to a
play index can select only `TITLE` and warn that `text`, `heading*`,
`auxiliary_text*` and `category*` do not occur. Iutil reports this but
does not reject an explicitly requested policy. Inspect `-vf` and adjust
the recipe; don't assume all instances of a field name have the same meaning.

**Zero eligible fields:** if all potential containers are filtered out, a
restrictive PEER resolver reports an empty container rather than
manufacturing a match from a hit's own coordinates. Correct the policy or
reset it to the legacy all-fields behavior.

**To restore all-fields PEER matching:** apply a custom recipe containing
`IncludeFields=*` and `ExcludeFields=<none>`, then verify with
`-show-peer`. `<none>` is a sentinel; an empty INI value is ignored by
the current registry parser.

**Unexpected search behavior:** this policy cannot globally hide terms from
a keyword search. Compare the same expression with `PEER` and with ordinary
`AND`. Use `Isearch -debug` to inspect PEER resolver profiling; see
[Bounded PEER searches](PeerSpan.md) for what the counters mean.

## Verification

Build with scoring tests enabled and run:

```sh
cmake -S . -B build -DIB_BUILD_SCORING_TESTS=ON
cmake --build build -j 6
ctest --test-dir build --output-on-failure
```

The policy tests cover exact/prefix matches, exclusion precedence, legacy
defaults, include ordering, self-contained INI serialization, XML import and
template normalization. The resolver tests exercise masks on nested fields
without changing existing scalar reference behavior for all-fields queries.
