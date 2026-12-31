#include "mirror_path.hxx"
#include <cstdlib>
#include <iostream>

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
  using ib_mirror::http_mirror_dir;
  using ib_mirror::http_url_from_path;
  using ib_mirror::cache_http_url;

  // Writer and reader must agree about the authority and non-default ports.
  require(http_mirror_dir("http", "example.com", "") == "http/example.com",
          "implicit HTTP default port");
  require(http_mirror_dir("http", "example.com", "80") == "http/example.com",
          "explicit HTTP default port shares the default resource");
  require(http_mirror_dir("https", "example.com", "443") == "https/example.com",
          "explicit HTTPS default port shares the default resource");
  require(http_mirror_dir("http", "example.com", "8080") == "http/example.com_8080",
          "non-default HTTP port belongs to the authority, not the scheme");
  require(http_mirror_dir("https", "example.com", "8443") == "https/example.com_8443",
          "non-default HTTPS port must distinguish the cached resource");
  require(http_mirror_dir("https", "example.com", "80") == "https/example.com_80",
          "HTTPS port 80 is not a default");
  require(http_mirror_dir("http", "example.com", "443") == "http/example.com_443",
          "HTTP port 443 is not a default");

  for (const auto scheme : {"http", "https"})
    for (const auto port : {"8080", "8443"})
      require(http_url_from_path(http_mirror_dir(scheme, "example.com", port) + "/doc_42.html", true)
              == std::string(scheme) + "://example.com:" + port + "/doc_42.html",
              "round-trip non-default web port without rewriting resource names");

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

  using ib_mirror::doctype_http_url;
  require(doctype_http_url("www.example.com/page") == "http://www.example.com/page",
          "old host-only www mirror remains readable");
  require(doctype_http_url("example.com_8080/page") == "http://example.com:8080/page",
          "old host-only numeric-port mirror remains readable");
  require(doctype_http_url("ftp.example.com_21/page").empty(),
          "FTP hostname is left to the existing FTP compatibility path");
  require(doctype_http_url("http_8080/example.com/page") == "http://example.com:8080/page",
          "old AUTOREMOTE scheme-port directory takes precedence over host-only inference");
  require(doctype_http_url("https/example.com_80/page") == "https://example.com:80/page",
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
