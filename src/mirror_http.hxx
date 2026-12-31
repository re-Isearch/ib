// HTTP transport shared by AUTOREMOTE and the legacy RLDCACHE resolver.
// The path codec remains independent of networking/OpenSSL.
#ifndef IB_MIRROR_HTTP_HXX
#define IB_MIRROR_HTTP_HXX
#include "mirror_path.hxx"
#include <httplib.h>
#include <optional>
#include <utility>

namespace ib_mirror {

template<class Client>
inline httplib::Result request_http(Client& cli, const Url& url)
{
  cli.set_url_encode(false); // request target is already an ASCII URI
  return cli.Get(url.target(), httplib::Headers{{"Host", url.authority()}});
}

inline std::optional<httplib::Response> fetch_http(Url url, std::string& error,
                                                  const std::string& cert = {},
                                                  bool verify = true)
{
  for (int redirects = 0; redirects <= 20; ++redirects)
    {
      if (!web_scheme(url.scheme)) { error = "Unsupported HTTP transport scheme"; return {}; }
      auto get = [&]() -> httplib::Result {
        if (url.scheme == "https")
          {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            // Explicit host/port constructor handles IPv6 (including a-f)
            // without the old universal-client authority regex.
            httplib::SSLClient cli(url.connection_host(), url.connection_port());
            if (!cert.empty()) cli.set_ca_cert_path(cert);
            cli.enable_server_certificate_verification(verify);
            return request_http(cli, url);
#else
            return httplib::Result(nullptr, httplib::Error::Connection);
#endif
          }
        httplib::Client cli(url.connection_host(), url.connection_port());
        return request_http(cli, url);
      };
#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
      (void)cert; (void)verify;
      if (url.scheme == "https") { error = "HTTPS requires OpenSSL"; return {}; }
#endif
      auto result = get();
      if (!result)
        { error = "HTTP transport error " + std::to_string(int(result.error())); return {}; }
      const int status = result->status;
      if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308)
        {
          const auto location = result->get_header_value("Location");
          if (location.empty()) { error = "Redirect without Location"; return {}; }
          const auto next = resolve_location(url, location);
          if (!next || !web_scheme(next->scheme))
            { error = "Invalid redirect Location"; return {}; }
          url = *next;
          continue;
        }
      // Content-Location is representation metadata, not a redirect.
      if (status < 200 || status >= 300 || status == 206)
        { error = "HTTP status " + std::to_string(status); return {}; }
      return std::move(result.value());
    }
  error = "Too many HTTP redirects";
  return {};
}
} // namespace ib_mirror
#endif
