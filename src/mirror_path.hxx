// Detect the explicit protocol-directory layout used by AUTOREMOTE
// and wget --protocol-directories. Never guess a scheme from a host-only
// path: HTTP and HTTPS may have identical host and resource names.
#ifndef IB_MIRROR_PATH_HXX
#define IB_MIRROR_PATH_HXX

#include <string>
#include <string_view>

namespace ib_mirror {

// Conservative subset of DOCTYPE::URL's supported methods with a remote
// authority component. Do not infer mirrors from local "file", generic
// "news"/"urn" directories, or unrecognized method names.
inline bool remote_scheme(std::string_view scheme)
{
  return scheme == "http" || scheme == "https" || scheme == "ftp" ||
         scheme == "ipfs" || scheme == "ipns" || scheme == "btfs" ||
         scheme == "efs" || scheme == "shttp" || scheme == "gopher" ||
         scheme == "ldap" || scheme == "nntp" || scheme == "wais" ||
         scheme == "x500" || scheme == "whois" || scheme == "z39_50s" ||
         scheme == "z39_50r" || scheme == "prospero";
}

// AUTOREMOTE formerly put non-default HTTP ports on the scheme directory
// (http_8080/host/...). Accept those records on read, but never write them.
inline bool numeric_port(std::string_view port)
{
  return !port.empty() && port.find_first_not_of("0123456789") == std::string_view::npos;
}

inline std::string_view legacy_http_port(std::string_view component)
{
  if (component.substr(0, 5) == "http_" && numeric_port(component.substr(5)))
    return component.substr(5);
  return {};
}

inline bool web_component(std::string_view component)
{
  return component == "http" || component == "https" || !legacy_http_port(component).empty();
}

// Canonical writer layout: scheme/host[_port]/resource. Omitting the
// scheme's own default port is safe; all other explicit ports distinguish
// independent resources (including HTTPS on port 80).
inline std::string http_mirror_dir(std::string_view scheme,
                                   std::string_view host, std::string_view port)
{
  std::string authority(scheme);
  authority += '/';
  authority += host;
  if (!port.empty() && !((scheme == "http" && port == "80") ||
                         (scheme == "https" && port == "443")))
    {
      authority += '_';
      authority += port;
    }
  return authority;
}

// Decode only an authority's numeric port suffix, never an underscore in
// a resource path. Keep historical http_PORT/host paths readable as well.
// DOCTYPE historically omits explicit HTTP :80; other callers may preserve it.
inline std::string http_url_from_path(std::string_view path, bool omit_http_80 = false)
{
  const auto slash = path.find('/');
  if (slash == std::string_view::npos) return {};
  auto scheme = path.substr(0, slash);
  auto port = legacy_http_port(scheme);
  if (!port.empty()) scheme = "http";
  if (scheme != "http" && scheme != "https") return {};

  const auto authority_end = path.find('/', slash + 1);
  auto host = path.substr(slash + 1, authority_end == std::string_view::npos
                                       ? std::string_view::npos
                                       : authority_end - slash - 1);
  if (host.empty() || host == "." || host == "..") return {};
  if (port.empty())
    {
      const auto underscore = host.rfind('_');
      if (underscore != std::string_view::npos && underscore != 0 &&
          numeric_port(host.substr(underscore + 1)))
        {
          port = host.substr(underscore + 1);
          host = host.substr(0, underscore);
        }
    }

  if (host == "." || host == "..") return {};

  std::string url(scheme);
  url += "://";
  url += host;
  if (!port.empty() && !(omit_http_80 && scheme == "http" && port == "80"))
    {
      url += ':';
      url += port;
    }
  if (authority_end != std::string_view::npos)
    url += path.substr(authority_end);
  return url;
}

// DOCTYPE also supports old host-only mirrors. Do not apply those
// heuristics to explicit scheme components, including legacy http_PORT.
// The historical FTP hostname fallback is handled by DOCTYPE itself.
inline std::string doctype_http_url(std::string_view path)
{
  const auto component = path.substr(0, path.find('/'));
  if (web_component(component)) return http_url_from_path(path, true);
  if (component.substr(0, 4) == "ftp.") return {};

  const auto n = component.size();
  const bool legacy_port = n >= 4 &&
    numeric_port(component.substr(n - 2)) &&
    (component[n - 3] == '_' || numeric_port(component.substr(n - 3, 1)));
  if (component.substr(0, 4) == "www." || legacy_port)
    return http_url_from_path(std::string("http/") + std::string(path), true);
  return {};
}

inline std::string_view root_from_path(std::string_view path)
{
  // Walk complete components from the outside in: a resource path may
  // itself contain a directory named "http" or "https".
  for (size_t slash = path.find('/'); slash != std::string_view::npos; )
    {
      const size_t end = path.find('/', slash + 1);
      if (end == std::string_view::npos) break;
      const auto component = path.substr(slash + 1, end - slash - 1);
      if (remote_scheme(component) || !legacy_http_port(component).empty())
        {
          const size_t authority_end = path.find('/', end + 1);
          const auto authority = path.substr(end + 1,
            authority_end == std::string_view::npos ? std::string_view::npos
                                                    : authority_end - end - 1);
          if (!authority.empty() && authority != "." && authority != "..")
            return path.substr(0, slash + 1);
        }
      slash = end;
    }
  return {};
}

// HTMLCACHE: with no configured mount use explicit protocol directories.
// With the old HTTPD_CACHE_ROOT option/environment variable, retain its
// meaning as a mount marker: a bare host below it is a legacy HTTP cache;
// an explicit scheme in the mount or directly below it takes precedence.
// A configured mount remains authoritative (no detection elsewhere).
inline std::string cache_http_url(std::string_view path, std::string_view mount = {})
{
  if (mount.empty())
    {
      if (web_component(path.substr(0, path.find('/'))))
        return http_url_from_path(path); // relative protocol/host/...
      const auto root = root_from_path(path);
      return root.empty() ? std::string() : http_url_from_path(path.substr(root.size()));
    }

  // Find the mount on a component boundary, as in the original cache
  // handler (the mount may be just a marker within an absolute pathname).
  size_t pos = path.find(mount);
  while (pos != std::string_view::npos)
    {
      const size_t end = pos + mount.size();
      if ((pos == 0 || mount.front() == '/' || path[pos - 1] == '/') &&
          (mount.back() == '/' || (end < path.size() && path[end] == '/')))
        {
          const size_t start = end + (mount.back() == '/' ? 0 : 1);
          const auto rest = path.substr(start);
          auto marker = mount;
          if (marker.back() == '/') marker.remove_suffix(1);
          const auto last = marker.rfind('/');
          const auto component = marker.substr(last == std::string_view::npos ? 0 : last + 1);
          if (web_component(component))
            {
              std::string relative(component);
              relative += '/';
              relative += rest;
              return http_url_from_path(relative);
            }
          if (web_component(rest.substr(0, rest.find('/'))))
            return http_url_from_path(rest);
          // Old custom CERN cache mount without a protocol directory.
          return http_url_from_path(std::string("http/") + std::string(rest));
        }
      pos = path.find(mount, pos + 1);
    }
  return {};
}

// Require affirmative evidence for every sampled live record, under the
// same root, even when the mirror contains several protocols or hosts.
class RootProbe {
  std::string candidate;
  bool consistent = true;
public:
  bool add(std::string_view path)
  {
    const auto root = root_from_path(path);
    if (!consistent || root.empty() ||
        (!candidate.empty() && std::string_view(candidate) != root))
      {
        consistent = false;
        return false;
      }
    if (candidate.empty()) candidate.assign(root.data(), root.size());
    return true;
  }
  std::string_view root() const
  {
    return consistent ? std::string_view(candidate) : std::string_view();
  }
};

} // namespace ib_mirror
#endif
