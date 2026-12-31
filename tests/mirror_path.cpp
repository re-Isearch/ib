#include "mirror_path.hxx"
#include <cstdlib>
#include <iostream>
#include <utility>

static void require(bool ok, const char* message)
{
  if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

int main()
{
  using ib_mirror::root_from_path;
  require(root_from_path("/Volumes/Celeritas/CoreQuarry/ib/build/").empty(),
          "ordinary common directory is not a mirror");
  require(root_from_path("/crawl/example.com/docs/").empty(),
          "host-only tree does not identify a protocol");
  require(root_from_path("/crawl/https-backup/example.com/").empty(),
          "scheme must be a complete directory component");
  require(root_from_path("/crawl/https/").empty(),
          "missing authority is not a mirror");
  require(root_from_path("/crawl/file/local/").empty(),
          "local file scheme must not imply a remote mirror");
  require(root_from_path("/crawl/news/stories/").empty(),
          "generic topical directory is not a mirror");
  for (auto path : {"/crawl/http/example.com/", "/crawl/https/example.com/",
                    "/crawl/ftp/example.com/", "/crawl/ipfs/QmCID/",
                    "/crawl/ipns/example.com/", "/crawl/btfs/CID/",
                    "/crawl/efs/authority/", "/crawl/https/example.com/http/resource/"})
    require(root_from_path(path) == "/crawl/", "recover protocol-directory root");

  ib_mirror::RootProbe probe;
  require(probe.root().empty(), "empty sample has no mirror root");
  require(probe.add("/crawl/http/example.com/") &&
          probe.add("/crawl/https/other.example/") &&
          probe.root() == "/crawl/", "mixed protocols and hosts share one root");
  require(!probe.add("/crawl/local/") && probe.root().empty(),
          "a common prefix alone is insufficient");

  ib_mirror::RootProbe mixed;
  require(mixed.add("/crawl/http/example.com/") &&
          !mixed.add("/other/https/example.com/") && mixed.root().empty(),
          "separate roots cannot be auto-configured as one mirror");
  using ib_mirror::http_url_from_path;
  using ib_mirror::cache_http_url;
  using ib_mirror::url_from_path;
  using ib_mirror::mirror_path;
  using ib_mirror::parse_url;

  const auto roundtrip = [](std::string_view input, std::string_view expected) {
    const auto relative = mirror_path(input);
    require(!relative.empty() && ib_mirror::versioned_path(relative),
            "writer uses the dedicated v2 namespace");
    require(url_from_path(relative) == expected, "reversible URL round trip");
    require(ib_mirror::relative_to_root("/mirror/" + relative, "/mirror") == relative,
            "root without trailing slash");
    require(ib_mirror::root_from_path("/mirror/" + relative) == "/mirror/",
            "v2 paths still identify a protocol-directory root");
  };
  roundtrip("HTTPS://ExAmPle.COM:443", "https://example.com/");
  roundtrip("http://example.com:080/docs/", "http://example.com/docs/");
  roundtrip("https://example.com:80/docs/?q=a+b&next=/a#section",
            "https://example.com:80/docs/?q=a+b&next=/a");
  roundtrip("https://example.com?next=/a", "https://example.com/?next=/a");
  roundtrip("http://[2001:DB8::1]:8080/a", "http://[2001:db8::1]:8080/a");
  roundtrip("https://example.com/a:b", "https://example.com/a:b");
  roundtrip("https://example.com/A", "https://example.com/A");
  roundtrip("https://example.com/a%2Fb?x=%26", "https://example.com/a%2Fb?x=%26");
  roundtrip("https://example.com/a//b/", "https://example.com/a//b/");
  roundtrip("https://example.com/a/../b/.", "https://example.com/b/");
  roundtrip("https://example.com/../../b", "https://example.com/b");
  roundtrip("https://example.com/a?", "https://example.com/a?");
  roundtrip("https://example.com/_._.html", "https://example.com/_._.html");
  roundtrip("https://example.com/index.html", "https://example.com/index.html");
  roundtrip("ipfs://QmExample", "ipfs://QmExample");
  roundtrip("ipfs://QmExample/", "ipfs://QmExample/");
  roundtrip("ipfs://QmExample/A_2.txt", "ipfs://QmExample/A_2.txt");
  roundtrip("ipns://example.com/dir?q=x", "ipns://example.com/dir?q=x");
  roundtrip("btfs://CID/part", "btfs://CID/part");
  roundtrip("efs://id/part", "efs://id/part");
  roundtrip("x500://host/resource", "x500://host/resource");
  roundtrip("ar://host/resource", "ar://host/resource");
  roundtrip("ftp://host:21/path_2", "ftp://host:21/path_2");
  roundtrip(std::string("https://host/") + std::string(350, 'A') + ".html",
            std::string("https://host/") + std::string(350, 'A') + ".html");
  for (const auto& pair : {std::pair{"https://host/","https://host/index.html"},
                           std::pair{"https://host/","https://host/_._.html"},
                           std::pair{"https://host/foo","https://host/foo/bar"},
                           std::pair{"https://host/foo","https://host/foo/"},
                           std::pair{"https://host/a:b","https://host/a_b"},
                           std::pair{"https://foo_123/a","https://foo:123/a"},
                           std::pair{"https://host/A","https://host/a"},
                           std::pair{"https://host/page?q=one","https://host/page?q=two"},
                           std::pair{"https://host/page","https://host/page?"},
                           std::pair{"ipfs://CID","ipfs://CID/child"}})
    {
      const auto lhs = mirror_path(pair.first), rhs = mirror_path(pair.second);
      require(lhs != rhs, "different resources must never share a filename");
      require(ib_mirror::lower_ascii(lhs) != ib_mirror::lower_ascii(rhs),
              "different resources remain distinct on case-insensitive filesystems");
    }
  require(mirror_path("http://HOST:80/a#x") == mirror_path("http://host/a"),
          "default port, scheme/host case and fragment are canonical");
  require(mirror_path("https://host/a?x=one") != mirror_path("https://host/a?x=two"),
          "retain the actual query");
  require(mirror_path("https://host:8443/a") != mirror_path("https://host/a"),
          "non-default HTTPS port remains part of identity");
  require(mirror_path("https://host/a?next=https://other/x") != mirror_path("https://host/a"),
          "nested URL in query is not treated as filesystem structure");
  require(mirror_path("https://user:password@host/").empty(), "reject URL credentials");
  require(mirror_path("https://host:65536/").empty(), "reject invalid port");
  require(mirror_path("https://[::1]:/").empty(), "reject missing port");
  require(mirror_path("https://2001:db8::1/a").empty(), "reject unbracketed IPv6");
  require(mirror_path("https:///path").empty(), "reject empty authority");
  require(mirror_path("https://host/a b").empty(), "reject raw whitespace");
  require(mirror_path("file:///tmp/file").empty(), "local file is not a mirror");
  require(ib_mirror::relative_to_root("/mirrorhttp/host/a", "/mirror").empty(),
          "configured root must match whole directory");
  require(ib_mirror::relative_to_root("/mirror/http/host/a", "/mirror/") == "http/host/a",
          "root with trailing slash");
  require(url_from_path("https/.ib-mirror-v2/a_host_/r_x_/wrong").empty(),
          "malformed reserved v2 namespace is not decoded as legacy");
  require(url_from_path("https/.ib-mirror-v2/a_host_/r_~zz_/resource").empty(),
          "reject invalid component escapes");
  require(cache_http_url("/proxy/" + mirror_path("https://host/a?x=/y")) ==
          "https://host/a?x=/y", "HTMLCACHE shares v2 reconstruction");
  require(cache_http_url("/proxy/" + mirror_path("https://host/a"), "/proxy/https/") ==
          "https://host/a", "configured scheme mount shares v2 reconstruction");
  require(ib_mirror::root_from_record("/mirror/ipfs/", "/mirror/ipfs/QmCID") == "/mirror/",
          "authority-only gateway cache file is mirror evidence");
  require(ib_mirror::root_from_record("/mirror/http/", "/mirror/http/README").empty(),
          "ordinary file under http directory is not sufficient evidence");

  // Test actual transport targets and redirect resolution independently of networking.
  const auto base = parse_url("https://host:8443/dir/page?a+b=c");
  require(base && base->target() == "/dir/page?a+b=c", "query included in request");
  const auto relative = ib_mirror::resolve_location(*base, "../new?q=1#fragment");
  require(relative && relative->canonical() == "https://host:8443/new?q=1", "relative redirect");
  const auto absolute = ib_mirror::resolve_location(*base, "https://other/path");
  require(absolute && absolute->canonical() == "https://other/path", "absolute redirect");
  const auto scheme_relative = ib_mirror::resolve_location(*base, "//other/path");
  require(scheme_relative && scheme_relative->canonical() == "https://other/path",
          "scheme-relative redirect does not inherit old non-default port");
  const auto query_only = ib_mirror::resolve_location(*base, "?q=two");
  require(query_only && query_only->canonical() == "https://host:8443/dir/page?q=two",
          "query-only redirect keeps document path");
  require(!ib_mirror::resolve_location(*base, "javascript:alert(1)"),
          "unsupported redirect refused");
  const auto ipns = parse_url("ipns://name/docs/?q=x");
  const auto gateway = ib_mirror::gateway_url(*ipns, "https://gateway:8443/prefix/");
  require(gateway && gateway->canonical() == "https://gateway:8443/prefix/ipns/name/docs/?q=x",
          "gateway transport preserves original resource and query");
  require(std::string_view(ib_mirror::default_gateway("ipns")) == ib_mirror::default_gateway("ipfs"),
          "IPNS uses the IPFS gateway");

  // Read paths created by previous releases, including ambiguous old
  // sentinel conventions, without moving or modifying them.
  require(url_from_path("http/host/docs/_._.html") == "http://host/docs/",
          "legacy directory sentinel restores trailing slash");
  require(url_from_path("http/host/docs/index.html") == "http://host/docs/index.html",
          "legacy literal index.html is not stripped");
  require(url_from_path("ftp/host/dir/a_2.txt") == "ftp://host/dir/a_2.txt",
          "non-web path underscore is not a port");
  require(url_from_path("ipfs/QmCID/a_2.txt") == "ipfs://QmCID/a_2.txt",
          "legacy IPFS filenames preserve underscores");
  require(url_from_path("HTTPS/Host/a") == "https://Host/a",
          "legacy uppercase scheme directories remain readable");
  require(root_from_path("/mirror/HTTPS/Host/") == "/mirror/",
          "legacy uppercase scheme evidence");
  require(url_from_path("x500/host/resource", true) == "x500://host/resource",
          "explicit x500 takes precedence over hostname heuristic");
  require(url_from_path("ar/host/resource", true) == "ar://host/resource",
          "short ar scheme is accepted");
  require(url_from_path("news/rec.bicycles.tech") == "news:rec.bicycles.tech",
          "legacy non-authority news syntax");
  require(url_from_path("https/[2001_db8__1]_8443/a") == "https://[2001:db8::1]:8443/a",
          "recover historical UrlToFile IPv6 authority");
  require(http_url_from_path("http/example.com_80/doc.html", true) == "http://example.com/doc.html",
          "DOCTYPE omits only default HTTP port 80");
  require(http_url_from_path("http/example.com_80/doc.html") == "http://example.com:80/doc.html",
          "HTMLREMOTE may preserve the explicit HTTP default port");
  require(http_url_from_path("https/example.com_80/doc.html", true) == "https://example.com:80/doc.html",
          "DOCTYPE must preserve HTTPS port 80");
  require(http_url_from_path("https/example.com_443/doc.html", true) == "https://example.com:443/doc.html",
          "explicit HTTPS port in an existing mirror is preserved");
  require(http_url_from_path("http/example.com_8080") == "http://example.com:8080",
          "authority-only HTTP path");
  require(http_url_from_path("http/example.com/a_80/b_123.html", true) == "http://example.com/a_80/b_123.html",
          "resource path underscores are not authority ports");
  require(http_url_from_path("https/host_name_8443/doc") == "https://host_name:8443/doc",
          "only the authority's final numeric suffix identifies the port");
  require(http_url_from_path("https/example.com_backup/doc") == "https://example.com_backup/doc",
          "nonnumeric authority suffix is not a port");
  require(http_url_from_path("http_8080/example.com/doc") == "http://example.com:8080/doc",
          "read old AUTOREMOTE scheme-port layout");
  require(root_from_path("/crawl/http_8080/example.com/") == "/crawl/",
          "old AUTOREMOTE port layout still identifies the mirror root");
  require(root_from_path("/crawl/http_backup/example.com/").empty(),
          "arbitrary scheme suffix is not evidence");
  require(http_url_from_path("http//doc").empty(), "missing authority is not a URL");
  require(http_url_from_path("http/../doc").empty(), "dot-dot authority is not a URL");

  require(url_from_path("www.example.com/page", true) == "http://www.example.com/page",
          "old host-only www mirror remains readable");
  require(url_from_path("example.com_8080/page", true) == "http://example.com:8080/page",
          "old host-only numeric-port mirror remains readable");
  require(url_from_path("ftp.example.com_21/page", true) == "ftp://ftp.example.com:21/page",
          "legacy FTP hostname remains readable");
  require(url_from_path("http_8080/example.com/page") == "http://example.com:8080/page",
          "old AUTOREMOTE scheme-port directory takes precedence over host-only inference");
  require(url_from_path("https/example.com_80/page") == "https://example.com:80/page",
          "DOCTYPE reconstruction preserves HTTPS port 80");

  // Unconfigured, configured modern, and configured old CERN cache mounts.
  require(cache_http_url("/proxy/http/example.com/page") == "http://example.com/page",
          "old default CERN HTTP layout");
  require(cache_http_url("/proxy/https/example.com_8443/page") == "https://example.com:8443/page",
          "auto-detect HTTPS cache protocol and port");
  require(cache_http_url("https/example.com/page") == "https://example.com/page",
          "relative HTTPS cache path");
  require(cache_http_url("/proxy/https/example.com/http/page") == "https://example.com/http/page",
          "resource subdirectory named http does not change the cache protocol");
  require(cache_http_url("/proxy/cache/example.com/page", "/cache/") == "http://example.com/page",
          "configured old host-only CERN mount");
  require(cache_http_url("/proxy/cache/https/example.com/page", "/cache/") == "https://example.com/page",
          "configured modern root with explicit HTTPS directory");
  require(cache_http_url("/proxy/cache/https/example.com_80/page", "/cache/https/") ==
          "https://example.com:80/page", "configured scheme mount preserves HTTPS and port");
  require(cache_http_url("/proxy/cache/http/example.com/page", "/cache/http/") == "http://example.com/page",
          "explicit legacy HTTP mount");
  require(cache_http_url("/proxy/cache/http_8080/example.com/page", "cache/http_8080/") ==
          "http://example.com:8080/page", "old AUTOREMOTE mount reads with port");
  require(cache_http_url("/proxy/notcache/example.com/page", "cache/").empty(),
          "configured mount must match a whole path component");
  require(cache_http_url("/other/https/example.com/page", "/cache/").empty(),
          "do not override an explicitly configured cache mount");
  require(cache_http_url("/proxy/example.com/page").empty(),
          "do not guess protocol for an unconfigured host-only tree");
  require(cache_http_url("/proxy/cache/", "/cache/").empty(),
          "configured mount with no authority is not a URL");

  require(cache_http_url("/proxy/cache/https/", "/cache/").empty(),
          "malformed explicit HTTPS path does not fall back to HTTP");

  std::cout << "Mirror path and URL regression tests passed\n";
}
