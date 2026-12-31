# IB mirror layout

New downloads from AUTOREMOTE and RLDCACHE share the URL identity and
filesystem codec in `src/mirror_path.hxx`. Existing indexes and cache
files are **not migrated**: the readers recognize the older protocol
directories (including `http_PORT/host` and `http/host_PORT`), gateway
resources, and explicitly configured host-only CERN cache mounts.

## New writes

A versioned namespace under each protocol directory separates new paths
from old host and resource files. The layout is:

    BASE/scheme/.ib-mirror-v2/a_<authority>_/r_<request-target>_/filename

The authority and request-target are encoded with a portable lowercase
alphabet; every other byte is escaped. Long values are split into
bounded chunks. The last component retains a portable original filename
or extension where possible, and directory URLs use `_._.html`. It is
not itself the URL identity: the decoder reconstructs the URL from the
encoded authority and request target and validates it by re-encoding.
For example, the following URLs represent independent resources even
on a case-insensitive filesystem:

- `https://host/foo`, `https://host/foo/`, and `https://host/foo/bar`
- `https://host/`, `https://host/index.html`, and `https://host/_._.html`
- `https://host/search?q=one` and `https://host/search?q=two`
- `https://host:80/foo` and `https://host/foo`
- `ipfs://CID`, `ipfs://CID/`, and `ipfs://CID/child`

Scheme and web hostname case, HTTP/HTTPS default ports, literal HTTP
dot segments and fragment-only differences are canonicalized. Query
strings and escaped bytes are retained. Userinfo is rejected rather
than written into a filename; non-ASCII DNS names need explicit IDNA
spelling. IPv6 literals use brackets in URLs and the explicit connection
host/port for transport.

The fetchers keep the requested URL as the cache identity even if the
HTTP transport uses a gateway or follows redirects. They check cache
root containment and commit successful complete responses by replacing
the file, not appending. The configured cache directory must be under
the user's control (not writable by an adversary racing filesystem
operations).

## Old paths

Old names continue to decode in place. In a legacy tree, `_._.html`
denotes a directory URL, and an `index.html` filename is retained because
a reader cannot distinguish an actual index.html resource from a
directory alias previously written by UrlToFile. Previously discarded
queries, non-default HTTPS ports and replaced path colons cannot be
recovered from old cache filenames; fetch such resources again to obtain
the new identity. No bulk rename or index rewrite is necessary.

The version namespace is reserved for the codec. Unrecognized or
malformed records under that marker fail rather than being interpreted
as legacy hosts. Extremely long URLs can still exceed the underlying
filesystem's total path length; retrieval fails instead of silently
colliding or truncating.

## Regression tests

With `IB_BUILD_SCORING_TESTS=ON`, CTest includes `mirror_path`,
`mirror_http` (local loopback only), and `mirror_pathname` (real IB
pathname and URL-to-file entry points). The HTTP test can optionally
be run directly with a local certificate and key to exercise HTTPS.
