# Managed PEER field policies

Unqualified PEER normally searches all DFDT field tables for a containing
field. Large, heavily structured records (notably Cirrus Wikipedia dumps)
can make this expensive and may include structural regions irrelevant to the
user's query. A per-physical-index policy restricts which fields may act as
PEER containers **without changing the index**.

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

The command also accepts a local INI or XML file:

```sh
Iutil -d WIKI -inject /path/to/custom-peer.ini
Iutil -d WIKI -inject /path/to/custom-peer.xml
```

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
byte-distance and order checks. An explicitly named field lookup is not
rewritten by this policy. In a VIDB, each physical IDB applies its own
configuration; no global policy is imposed across all components.

## Template application and precedence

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
a policy, apply the desired template explicitly again.

Applying a template does not change the index's `DbInfo.DateLastModified`
metadata; that timestamp is retained for index data updates. INI remains the
canonical stored format, while XML remains an accepted input format. JSON and
YAML are not required.

## Verification

Build with scoring tests enabled and run:

```sh
cmake -S . -B build -DIB_BUILD_SCORING_TESTS=ON
cmake --build build -j
ctest --test-dir build -R '^peer_(policy|resolver|span)$' --output-on-failure
```

The policy tests cover exact/prefix matches, exclusion precedence, legacy
defaults, include ordering, self-contained INI serialization, XML import and
template normalization. The resolver tests exercise masks on nested fields
without changing existing scalar reference behavior for all-fields queries.
