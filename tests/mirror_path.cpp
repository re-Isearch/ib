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
  std::cout << "Mirror path detection passed\n";
}
