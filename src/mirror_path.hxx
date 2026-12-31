// Shared URL identity and mirror-path codec. New writes use a versioned
// namespace below the scheme; old wget, AUTOREMOTE and CERN cache paths
// remain readable. A filename is never built from unescaped URL components.
#ifndef IB_MIRROR_PATH_HXX
#define IB_MIRROR_PATH_HXX

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ib_mirror {

inline constexpr std::string_view version_dir = ".ib-mirror-v2";

inline bool web_scheme(std::string_view scheme)
{
  return scheme == "http" || scheme == "https";
}

inline bool gateway_scheme(std::string_view scheme)
{
  return scheme == "ipfs" || scheme == "ipns" || scheme == "btfs" || scheme == "efs";
}

inline const char* default_gateway(std::string_view scheme)
{
  if (scheme == "ipfs" || scheme == "ipns") return "https://ipfs.io";
  if (scheme == "btfs") return "https://gateway.btfs.io";
  if (scheme == "efs") return "http://exodus.exodao.net";
  return "";
}

// Keep the decoder's known methods and root probe in agreement. file,
// news and urn are explicitly readable but not evidence of a remote tree.
inline bool remote_scheme(std::string_view scheme)
{
  return web_scheme(scheme) || gateway_scheme(scheme) || scheme == "ar" ||
         scheme == "ftp" || scheme == "shttp" || scheme == "gopher" ||
         scheme == "ldap" || scheme == "nntp" || scheme == "wais" ||
         scheme == "x500" || scheme == "whois" || scheme == "z39_50s" ||
         scheme == "z39_50r" || scheme == "prospero";
}

inline bool known_scheme(std::string_view scheme)
{
  return remote_scheme(scheme) || scheme == "file" || scheme == "news" || scheme == "urn";
}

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
  return web_scheme(component) || !legacy_http_port(component).empty();
}

inline char lower_ascii(char c)
{
  return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
}

inline std::string lower_ascii(std::string_view s)
{
  std::string result(s);
  for (auto& c : result) c = lower_ascii(c);
  return result;
}

inline int hex_value(char c)
{
  c = lower_ascii(c);
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

inline int port_number(std::string_view s)
{
  if (!numeric_port(s)) return 0;
  unsigned n = 0;
  for (char c : s)
    {
      n = n * 10 + unsigned(c - '0');
      if (n > 65535) return 0;
    }
  return int(n);
}

inline bool clean_uri(std::string_view s)
{
  for (unsigned char c : s)
    if (c <= 32 || c == 127 || c == '\\') return false;
  return true;
}

// Keep percent escapes and query delimiters as supplied; percent-encode
// raw UTF-8 bytes for the HTTP request target rather than re-encoding '+'.
inline std::string uri_ascii(std::string_view s)
{
  const char hex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s)
    if (c < 128) out += char(c);
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  return out;
}

// Remove literal dot segments without collapsing repeated slashes or
// interpreting escaped characters. This also resolves relative redirects.
inline std::string normalize_path(std::string_view path)
{
  if (path.empty() || path.front() != '/') return std::string(path);
  std::vector<std::string_view> parts;
  size_t start = 1;
  for (;;)
    {
      const auto end = path.find('/', start);
      const auto part = path.substr(start, end == std::string_view::npos
                                           ? std::string_view::npos : end - start);
      if (part == "..")
        {
          if (!parts.empty()) parts.pop_back();
          if (end == std::string_view::npos) parts.emplace_back();
        }
      else if (part == ".")
        {
          if (end == std::string_view::npos) parts.emplace_back();
        }
      else parts.push_back(part);
      if (end == std::string_view::npos) break;
      start = end + 1;
    }
  std::string result = "/";
  for (size_t i = 0; i < parts.size(); ++i)
    {
      if (i) result += '/';
      result += parts[i];
    }
  return result;
}

struct Url {
  std::string scheme, host, port, path, query; // query includes '?' if present

  std::string authority() const
  {
    return port.empty() ? host : host + ":" + port;
  }
  std::string site() const { return scheme + "://" + authority(); }
  std::string target() const { return path + query; }
  std::string canonical() const { return site() + target(); }
  std::string connection_host() const
  {
    return host.size() >= 2 && host.front() == '[' && host.back() == ']'
      ? host.substr(1, host.size() - 2) : host;
  }
  int connection_port() const
  {
    return port.empty() ? (scheme == "https" ? 443 : 80) : port_number(port);
  }
};

inline std::optional<Url> parse_url(std::string_view input)
{
  // Fragments identify locations within a representation, not a resource.
  input = input.substr(0, input.find('#'));
  if (!clean_uri(input)) return {};
  const auto separator = input.find("://");
  if (separator == std::string_view::npos) return {};
  Url u;
  u.scheme = lower_ascii(input.substr(0, separator));
  if (!known_scheme(u.scheme)) return {};

  const auto rest = input.substr(separator + 3);
  const auto end = rest.find_first_of("/?");
  const auto authority = rest.substr(0, end);
  std::string_view host, port;
  // Do not store userinfo/credentials in a mirror path.
  if (authority.find('@') != std::string_view::npos) return {};
  bool explicit_port = false;
  if (!authority.empty() && authority.front() == '[')
    {
      const auto close = authority.find(']');
      if (close == std::string_view::npos || close < 2) return {};
      host = authority.substr(0, close + 1);
      const auto address = host.substr(1, host.size() - 2);
      if (address.find(':') == std::string_view::npos ||
          address.find_first_not_of("0123456789abcdefABCDEF:.") != std::string_view::npos)
        return {};
      if (close + 1 < authority.size())
        {
          if (authority[close + 1] != ':') return {};
          explicit_port = true;
          port = authority.substr(close + 2);
        }
    }
  else
    {
      const auto colon = authority.find(':');
      host = authority.substr(0, colon);
      explicit_port = colon != std::string_view::npos;
      if (explicit_port) port = authority.substr(colon + 1);
      if (host.find_first_of("[]") != std::string_view::npos) return {};
    }
  if (host.empty() && u.scheme != "file") return {};
  if (host == "." || host == "..") return {};
  for (unsigned char c : host)
    if (c >= 128) return {}; // explicit IDNA (punycode) required for DNS
  u.host = web_scheme(u.scheme) ? lower_ascii(host) : std::string(host);
  if (explicit_port)
    {
      const int n = port_number(port);
      if (!n || u.scheme == "file") return {};
      if (!((u.scheme == "http" && n == 80) || (u.scheme == "https" && n == 443)))
        u.port = std::to_string(n);
    }
  const auto target = end == std::string_view::npos ? std::string_view() : rest.substr(end);
  const auto question = target.find('?');
  u.path = uri_ascii(target.substr(0, question));
  if (question != std::string_view::npos) u.query = uri_ascii(target.substr(question));
  if (u.scheme == "file" && (u.path.empty() || u.path.front() != '/')) return {};
  if (web_scheme(u.scheme))
    u.path = u.path.empty() ? "/" : normalize_path(u.path);
  return u;
}

// Resolve a redirect against the actual transport URL (including a gateway).
// Preserve the requested URL as the cache identity; only the transport moves.
inline std::optional<Url> resolve_location(const Url& base, std::string_view location)
{
  location = location.substr(0, location.find('#'));
  if (!clean_uri(location)) return {};
  const auto first = location.find_first_of("/?");
  const auto colon = location.find(':');
  if (colon != std::string_view::npos && colon < first)
    return parse_url(location); // absolute or unsupported scheme
  if (location.substr(0, 2) == "//") return parse_url(base.scheme + ":" + std::string(location));
  if (location.empty()) return base;
  if (location.front() == '?') return parse_url(base.site() + base.path + std::string(location));
  if (location.front() == '/') return parse_url(base.site() + std::string(location));
  const auto slash = base.path.rfind('/');
  const auto directory = slash == std::string::npos ? "/" : base.path.substr(0, slash + 1);
  return parse_url(base.site() + directory + std::string(location));
}

inline std::optional<Url> gateway_url(const Url& resource, std::string_view gateway)
{
  auto base = parse_url(gateway);
  if (!base || !web_scheme(base->scheme) || !gateway_scheme(resource.scheme) ||
      !base->query.empty()) return {};
  std::string prefix = base->path;
  if (!prefix.empty() && prefix.back() == '/') prefix.pop_back();
  return parse_url(base->site() + prefix + "/" + resource.scheme + "/" +
                   resource.authority() + resource.target());
}

// Encode all bytes except a portable lowercase subset. Case-sensitive
// URL paths/CIDs are distinct even on case-insensitive filesystems. Prefix
// every chunk so '.', '..', reserved DOS names and separators are impossible.
inline std::string encode_component(std::string_view value)
{
  const char hex[] = "0123456789abcdef";
  std::string out;
  for (unsigned char c : value)
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '.' || c == '_' || c == '-')
      out += char(c);
    else { out += '~'; out += hex[c >> 4]; out += hex[c & 15]; }
  return out;
}

inline std::optional<std::string> decode_component(std::string_view encoded)
{
  std::string out;
  for (size_t i = 0; i < encoded.size(); ++i)
    {
      char c = encoded[i];
      if (c == '~')
        {
          if (i + 2 >= encoded.size()) return {};
          const int hi = hex_value(encoded[i+1]), lo = hex_value(encoded[i+2]);
          if (hi < 0 || lo < 0) return {};
          c = char(hi * 16 + lo);
          i += 2;
        }
      out += c;
    }
  return out;
}

inline void append_chunks(std::string& path, char kind, std::string_view value)
{
  const std::string encoded = encode_component(value);
  // Stay well below NAME_MAX, including any escape expansion. Chunks are
  // reassembled before decoding; exact boundaries are canonical.
  constexpr size_t chunk_size = 100;
  for (size_t i = 0;; i += chunk_size)
    {
      path += '/'; path += kind; path += '_';
      const auto chunk = std::string_view(encoded).substr(i, chunk_size);
      path += chunk;
      // A trailing '.' is unsafe on some filesystems. Each chunk has an
      // explicit terminator, which is not part of the escaped value.
      path += '_';
      if (encoded.size() - i <= chunk_size) break;
    }
}

inline std::string resource_leaf(const Url& u)
{
  if (!u.path.empty() && u.path.back() == '/') return "_._.html";
  const auto name = std::string_view(u.path).substr(u.path.find_last_of('/') == std::string::npos
                                                ? 0 : u.path.find_last_of('/') + 1);
  // Keep the familiar filename (and extension-based autodetection) when
  // portable. Resource-specific directories make leaf collisions harmless.
  if (!name.empty() && name.size() <= 120 && name.front() != '.' && name.back() != '.' &&
      name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string_view::npos)
    {
      const auto stem = lower_ascii(name.substr(0, name.find('.')));
      const bool reserved = stem == "con" || stem == "prn" || stem == "aux" ||
                            stem == "nul" ||
        (stem.size() == 4 && (stem.substr(0,3) == "com" || stem.substr(0,3) == "lpt") &&
         stem.back() >= '0' && stem.back() <= '9');
      if (!reserved) return std::string(name);
    }
  const auto dot = name.find_last_of('.');
  if (dot != std::string_view::npos && dot + 1 < name.size())
    {
      const auto ext = lower_ascii(name.substr(dot + 1));
      if (ext.size() <= 16 && ext.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") == std::string::npos)
        return "resource." + ext;
    }
  return "resource";
}

inline std::string mirror_path(const Url& u)
{
  if (!known_scheme(u.scheme) || u.scheme == "file" || u.host.empty()) return {};
  std::string relative = u.scheme + "/" + std::string(version_dir);
  append_chunks(relative, 'a', u.authority());
  append_chunks(relative, 'r', u.target());
  relative += '/';
  relative += resource_leaf(u);
  return relative;
}

inline std::string mirror_path(std::string_view url)
{
  const auto parsed = parse_url(url);
  return parsed ? mirror_path(*parsed) : std::string();
}

inline std::string local_path(std::string_view base, std::string_view relative)
{
  if (relative.empty()) return {};
  std::string result(base);
  if (!result.empty() && result.back() != '/') result += '/';
  result += relative;
  return result;
}

// Both writers check containment before and after creating directories,
// including pre-existing symlinks. As usual the cache directory must not be
// writable by an adversary racing the actual file open.
inline bool contained_path(std::string_view base, std::string_view file)
{
  namespace fs = std::filesystem;
  if (file.empty()) return false;
  std::error_code ec;
  const auto root_abs = fs::absolute(fs::path(base.empty() ? "." : std::string(base)), ec);
  if (ec) return false;
  const auto root = fs::weakly_canonical(root_abs, ec);
  if (ec) return false;
  const auto file_abs = fs::absolute(fs::path(std::string(file)), ec);
  if (ec) return false;
  const auto path = fs::weakly_canonical(file_abs, ec);
  if (ec) return false;
  auto it = path.begin();
  for (const auto& component : root)
    {
      if (it == path.end() || *it != component) return false;
      ++it;
    }
  return it != path.end();
}

inline std::string_view relative_to_root(std::string_view path, std::string_view root)
{
  if (root.empty()) return {};
  while (root.size() > 1 && root.back() == '/') root.remove_suffix(1);
  if (path.substr(0, root.size()) != root || path.size() <= root.size()) return {};
  if (root.back() != '/' && path[root.size()] != '/') return {};
  auto relative = path.substr(root.size());
  while (!relative.empty() && relative.front() == '/') relative.remove_prefix(1);
  return relative;
}

inline bool versioned_path(std::string_view path)
{
  const auto slash = path.find('/');
  if (slash == std::string_view::npos) return false;
  const auto rest = path.substr(slash + 1);
  return rest.substr(0, rest.find('/')) == version_dir;
}

inline std::string versioned_url(std::string_view path)
{
  if (!versioned_path(path)) return {};
  const auto slash = path.find('/');
  const auto scheme = path.substr(0, slash);
  auto rest = path.substr(slash + 1 + version_dir.size());
  if (rest.empty() || rest.front() != '/') return {};
  rest.remove_prefix(1);
  std::string authority, target;
  bool have_a = false, have_r = false;
  for (;;)
    {
      const auto end = rest.find('/');
      if (end == std::string_view::npos) break; // final resource filename
      const auto component = rest.substr(0, end);
      if (component.size() < 3 || component[1] != '_' || component.back() != '_') return {};
      const auto chunk = component.substr(2, component.size() - 3);
      if (component.front() == 'a' && !have_r)
        { authority += chunk; have_a = true; }
      else if (component.front() == 'r' && have_a)
        { target += chunk; have_r = true; }
      else return {};
      rest.remove_prefix(end + 1);
    }
  if (!have_a || !have_r || rest.empty()) return {};
  const auto a = decode_component(authority), r = decode_component(target);
  if (!a || !r) return {};
  const auto url = parse_url(std::string(scheme) + "://" + *a + *r);
  // Verify exact re-encoding. Invalid or noncanonical v2 records never
  // accidentally become plausible legacy URLs.
  return url && mirror_path(*url) == path ? url->canonical() : std::string();
}

// Read the legacy protocol/host[_port]/resource form, including the old
// AUTOREMOTE http_PORT/host layout. Only the authority may contain a port.
// Legacy URL spelling is left intact apart from the historical HTTP :80
// normalization requested by DOCTYPE and the directory-page sentinel.
inline std::string legacy_url(std::string_view path, bool omit_http_80 = false)
{
  const auto slash = path.find('/');
  if (slash == std::string_view::npos) return {};
  const std::string normalized_scheme = lower_ascii(path.substr(0, slash));
  std::string_view scheme = normalized_scheme;
  auto port = legacy_http_port(scheme);
  if (!port.empty()) scheme = "http";
  if (!known_scheme(scheme)) return {};
  const auto authority_end = path.find('/', slash + 1);
  auto host = path.substr(slash + 1, authority_end == std::string_view::npos
                                        ? std::string_view::npos : authority_end - slash - 1);
  if ((host.empty() && scheme != "file") || host == "." || host == "..") return {};
  std::string restored_host(host);
  if (port.empty() && scheme != "file" && scheme != "news" && scheme != "urn")
    {
      const auto underscore = host.rfind('_');
      if (underscore != std::string_view::npos && underscore != 0 &&
          numeric_port(host.substr(underscore + 1)))
        { port = host.substr(underscore + 1); restored_host = std::string(host.substr(0, underscore)); }
      // UrlToFile historically replaced colons in IPv6 authorities.
      if (!restored_host.empty() && restored_host.front() == '[' && restored_host.back() == ']')
        for (auto& c : restored_host) if (c == '_') c = ':';
    }
  if (restored_host == "." || restored_host == "..") return {};
  std::string url(scheme);
  url += scheme == "news" ? ":" : "://";
  url += restored_host;
  if (!port.empty() && !(omit_http_80 && scheme == "http" && port == "80"))
    { url += ':'; url += port; }
  if (authority_end != std::string_view::npos)
    {
      auto target = path.substr(authority_end);
      constexpr std::string_view sentinel = "/_._.html";
      if (target.size() >= sentinel.size() && target.substr(target.size() - sentinel.size()) == sentinel)
        target.remove_suffix(sentinel.size() - 1); // retain directory slash
      url += target;
    }
  return url;
}

inline std::string http_url_from_path(std::string_view path, bool omit_http_80 = false)
{
  const auto component = path.substr(0, path.find('/'));
  if (!web_component(lower_ascii(component))) return {};
  return versioned_path(path) ? versioned_url(path) : legacy_url(path, omit_http_80);
}

// Legacy names without an explicit scheme are accepted only in a known
// mirror. Never rewrite an explicit protocol such as x500 as HTTP.
inline std::string url_from_path(std::string_view path, bool host_only = false,
                                 bool omit_http_80 = true)
{
  const auto component = path.substr(0, path.find('/'));
  if (versioned_path(path)) return versioned_url(path);
  const std::string normalized = lower_ascii(component);
  if (known_scheme(normalized) || !legacy_http_port(normalized).empty())
    return legacy_url(path, omit_http_80);
  if (!host_only) return {};
  if (component.substr(0, 4) == "ftp.")
    return legacy_url(std::string("ftp/") + std::string(path), omit_http_80);
  const auto n = component.size();
  const bool legacy_port = n >= 4 && numeric_port(component.substr(n-2)) &&
      (component[n-3] == '_' || numeric_port(component.substr(n-3, 1)));
  if (component.substr(0, 4) == "www." || legacy_port)
    return legacy_url(std::string("http/") + std::string(path), omit_http_80);
  return {};
}

inline std::string_view root_from_path(std::string_view path)
{
  // Walk complete components from the outside in; protocol-like names
  // deeper in a resource path do not change the root.
  for (size_t slash = path.find('/'); slash != std::string_view::npos; )
    {
      const size_t end = path.find('/', slash + 1);
      if (end == std::string_view::npos) break;
      const auto component = path.substr(slash + 1, end - slash - 1);
      const std::string normalized = lower_ascii(component);
      if (remote_scheme(normalized) || !legacy_http_port(normalized).empty())
        {
          const auto rest = path.substr(end + 1);
          const auto authority = rest.substr(0, rest.find('/'));
          if (authority == version_dir)
            {
              const auto a = rest.size() > version_dir.size()
                ? rest.substr(version_dir.size() + 1) : std::string_view();
              if (a.substr(0, 2) == "a_" && a.size() > 3)
                return path.substr(0, slash + 1);
            }
          else if (!authority.empty() && authority != "." && authority != "..")
            return path.substr(0, slash + 1);
        }
      slash = end;
    }
  return {};
}

// HTMLCACHE supports both default protocol-directory detection and the
// historical explicitly configured mount marker (host-only means HTTP).
inline std::string cache_http_url(std::string_view path, std::string_view mount = {})
{
  if (mount.empty())
    {
      if (web_component(lower_ascii(path.substr(0, path.find('/'))))) return http_url_from_path(path);
      const auto root = root_from_path(path);
      return root.empty() ? std::string() : http_url_from_path(path.substr(root.size()));
    }
  size_t pos = path.find(mount);
  while (pos != std::string_view::npos)
    {
      const size_t end = pos + mount.size();
      if ((pos == 0 || mount.front() == '/' || path[pos-1] == '/') &&
          (mount.back() == '/' || (end < path.size() && path[end] == '/')))
        {
          const auto rest = path.substr(end + (mount.back() == '/' ? 0 : 1));
          auto marker = mount;
          if (marker.back() == '/') marker.remove_suffix(1);
          const auto last = marker.rfind('/');
          const auto component = marker.substr(last == std::string_view::npos ? 0 : last+1);
          if (web_component(lower_ascii(component)))
            return http_url_from_path(std::string(component) + "/" + std::string(rest));
          if (web_component(lower_ascii(rest.substr(0, rest.find('/'))))) return http_url_from_path(rest);
          return http_url_from_path(std::string("http/") + std::string(rest));
        }
      pos = path.find(mount, pos + 1);
    }
  return {};
}

// Only gateway authority-only files need to use the filename as evidence.
// Keep the stricter directory-based probe for ordinary web trees.
inline std::string_view root_from_record(std::string_view directory, std::string_view full)
{
  const auto root = root_from_path(directory);
  if (!root.empty()) return root;
  auto dir = directory;
  while (!dir.empty() && dir.back() == '/') dir.remove_suffix(1);
  const auto slash = dir.rfind('/');
  const auto component = dir.substr(slash == std::string_view::npos ? 0 : slash + 1);
  return gateway_scheme(lower_ascii(component)) ? root_from_path(full) : std::string_view();
}

class RootProbe {
  std::string candidate;
  bool consistent = true;
private:
  bool add_root(std::string_view root)
  {
    if (!consistent || root.empty() ||
        (!candidate.empty() && std::string_view(candidate) != root))
      { consistent = false; return false; }
    if (candidate.empty()) candidate.assign(root.data(), root.size());
    return true;
  }
public:
  bool add(std::string_view path) { return add_root(root_from_path(path)); }
  bool add_record(std::string_view directory, std::string_view full)
  {
    return add_root(root_from_record(directory, full));
  }
  std::string_view root() const
  {
    return consistent ? std::string_view(candidate) : std::string_view();
  }
};

} // namespace ib_mirror
#endif
