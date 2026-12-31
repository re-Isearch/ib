#include "mirror_http.hxx"
#include "mirror_file.hxx"
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

static void require(bool ok, const char* message)
{
  if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

int main(int argc, char** argv)
{
  (void)argc; (void)argv;
  namespace fs = std::filesystem;
  using namespace ib_mirror;
  // Actual HTTP transport, without depending on external websites.
  httplib::Server server;
  std::atomic<int> requests{0};
  server.Get("/query", [&](const httplib::Request& req, httplib::Response& res) {
    ++requests;
    // The raw query, including +, must reach the server unchanged.
    res.set_content(req.target, "text/plain");
    res.set_header("Content-Location", "/not-a-redirect");
  });
  server.Get("/dir/start", [](const auto&, auto& res) {
    res.set_redirect("../query?q=a+b&next=/path#fragment");
  });
  server.Get("/binary", [](const auto&, auto& res) {
    res.set_content(std::string("A\0B", 3), "application/octet-stream");
  });
  server.Get("/fail", [](const auto&, auto& res) { res.status = 404; });
  const int port = server.bind_to_any_port("127.0.0.1");
  require(port > 0, "could not bind loopback HTTP regression server");
  const auto endpoint = std::string("http://127.0.0.1:") + std::to_string(port);
  server.Get("/absolute", [&](const auto&, auto& res) {
    res.set_redirect(endpoint + "/query?absolute=yes");
  });
  std::thread listener([&] { server.listen_after_bind(); });
  for (int i = 0; i < 200 && !server.is_running(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  require(server.is_running(), "loopback server did not start");
  std::string error;
  auto fetch = [&](std::string_view target) {
    return fetch_http(*parse_url(endpoint + std::string(target)), error);
  };
  auto response = fetch("/query?q=a+b&next=/path");
  require(response && response->body == "/query?q=a+b&next=/path",
          "raw query transmitted correctly; Content-Location is not a redirect");
  response = fetch("/dir/start");
  require(response && response->body == "/query?q=a+b&next=/path",
          "relative redirect resolved against requested resource");
  response = fetch("/absolute");
  require(response && response->body == "/query?absolute=yes", "absolute redirect followed");
  response = fetch("/binary");
  require(response && response->body == std::string("A\0B", 3), "binary body preserved");
  require(!fetch("/fail"), "HTTP error is not a successful cache response");
  require(requests == 3, "unexpected requests or redirects");
  server.stop();
  listener.join();

  httplib::Server ipv6;
  ipv6.Get("/ipv6", [](const auto& req, auto& res) {
    res.set_content(req.get_header_value("Host"), "text/plain");
  });
  const int ipv6_port = ipv6.bind_to_any_port("::1");
  if (ipv6_port > 0)
    {
      std::thread ipv6_listener([&] { ipv6.listen_after_bind(); });
      for (int i = 0; i < 200 && !ipv6.is_running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      require(ipv6.is_running(), "IPv6 loopback server did not start");
      const auto address = std::string("[::1]:") + std::to_string(ipv6_port);
      response = fetch_http(*parse_url("http://" + address + "/ipv6"), error);
      require(response && response->body == address, "IPv6 HTTP authority and Host header");
      ipv6.stop();
      ipv6_listener.join();
    }
  else std::cout << "IPv6 loopback unavailable; codec IPv6 tests still apply\n";

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
  // Optional locally-generated test certificate+key; no fixture private
  // key is committed. A normal CTest run requires no TLS setup.
  if (argc == 3)
    {
      httplib::SSLServer tls(argv[1], argv[2]);
      require(tls.is_valid(), "test TLS server certificate");
      tls.Get("/tls", [](const auto& req, auto& res) {
        res.set_content(req.target, "text/plain");
      });
      const int tls_port = tls.bind_to_any_port("127.0.0.1");
      require(tls_port > 0, "could not bind TLS regression server");
      std::thread tls_listener([&] { tls.listen_after_bind(); });
      for (int i = 0; i < 200 && !tls.is_running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      require(tls.is_running(), "TLS server did not start");
      const auto address = std::string("https://127.0.0.1:") + std::to_string(tls_port);
      response = fetch_http(*parse_url(address + "/tls?q=a+b"), error, argv[1], true);
      if (!response) std::cerr << error << '\n';
      require(response && response->body == "/tls?q=a+b", "verified HTTPS on non-default port");
      tls.stop();
      tls_listener.join();
    }
#endif

  // Existing plain mirrors, v2 representations and conflicting URL
  // prefixes can physically coexist. Failed writes leave the old file.
  char scratch[] = "mirror-file-test-XXXXXX";
  const char* made = mkdtemp(scratch);
  require(made != nullptr, "create cache regression directory");
  const fs::path workspace(made), root = workspace / "cache";
  struct Cleanup {
    fs::path path;
    ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
  } cleanup{workspace};
  fs::create_directories(root / "https" / "host");
  {
    std::ofstream legacy(root / "https" / "host" / "foo");
    legacy << "legacy";
  }

  for (const auto url : {"https://host/foo", "https://host/foo/bar", "https://host/foo/",
                         "https://host/foo?query=one", "https://host/foo?query=two",
                         "https://host/_._.html", "https://host/", "https://host/index.html"})
    {
      const auto path = local_path(root.string(), mirror_path(url));
      fs::create_directories(fs::path(path).parent_path());
      require(contained_path(root.string(), path), "encoded file confined to cache");
      CacheFile file(root.string(), path);
      require(file.get() && std::fwrite("one", 1, 3, file.get()) == 3 && file.commit(),
              "commit individual cache representation");
      require(url_from_path(relative_to_root(path, root.string())) ==
              parse_url(url)->canonical(), "actual written path round trips");
    }
  const auto path = local_path(root.string(), mirror_path("https://host/foo"));
  {
    CacheFile abandoned(root.string(), path);
    require(abandoned.get() && std::fwrite("bad", 1, 3, abandoned.get()) == 3,
            "stage an incomplete write");
  }
  std::ifstream existing(path, std::ios::binary);
  require(std::string(std::istreambuf_iterator<char>(existing), {}) == "one",
          "abandoned write did not destroy existing cache");
  existing.close();
  {
    CacheFile replacement(root.string(), path);
    const std::string binary("A\0B", 3);
    require(replacement.get() && std::fwrite(binary.data(), 1, binary.size(), replacement.get()) == 3 &&
            replacement.commit(), "replace cache file");
  }
  std::ifstream replaced(path, std::ios::binary);
  require(std::string(std::istreambuf_iterator<char>(replaced), {}) == std::string("A\0B", 3),
          "cache writer replaces instead of appending or adding a newline");
  std::ifstream legacy(root / "https" / "host" / "foo");
  require(std::string(std::istreambuf_iterator<char>(legacy), {}) == "legacy",
          "existing mirror file was untouched");

  fs::create_directories(workspace / "outside");
  std::error_code ec;
  fs::create_directory_symlink(fs::absolute(workspace / "outside"), root / "link", ec);
  if (!ec) require(!contained_path(root.string(), (root / "link" / "escape").string()),
                   "reject pre-existing escaping symlink");
  require(!contained_path(root.string(), (root / ".." / "outside" / "escape").string()),
          "reject path traversal beyond the root");
  std::cout << "Mirror HTTP and filesystem regression tests passed\n";
}
