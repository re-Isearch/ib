#include "common.hxx"
#include "pathname.hxx"
#include "mirror_path.hxx"
#include <cstdlib>
#include <iostream>

static void require(bool ok, const char* message)
{
  if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

int main()
{
  // Exercise the real IB entry points, not a model of STRING/path handling.
  for (const char* input : {"https://host/", "https://host/docs/", "https://host?next=/",
                            "https://host/docs/?q=/", "https://host/?next=/a#part",
                            "https://[2001:db8::1]:8443/page", "ipfs://CID/"})
    {
      const STRING url(input);
      const PATHNAME path(url);
      require(path.GetFullFileName() == url, "PATHNAME must preserve raw URL spelling");
      const auto relative = ib_mirror::mirror_path(input);
      const auto expected = ib_mirror::local_path("/mirror", relative);
      const STRING filename = UrlToFile("/mirror", url);
      require(filename == expected.c_str(), "UrlToFile uses the shared writer");
      require(ib_mirror::url_from_path(
                ib_mirror::relative_to_root(filename.c_str(), "/mirror/")) ==
              ib_mirror::parse_url(input)->canonical(), "IB writer round trip");
    }
  require(UrlToFile("/mirror", "https://user:pass@host/").IsEmpty(), "invalid URL has no cache file");
  const PATHNAME local("/no-such-ib-test-dir/ib-mirror-regression-file.html");
  require(local.GetFullFileName() == "/no-such-ib-test-dir/ib-mirror-regression-file.html", "local pathname behavior is unchanged");
  std::cout << "IB PATHNAME and UrlToFile regression tests passed\n";
}
