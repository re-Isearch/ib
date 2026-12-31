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

inline std::string_view root_from_path(std::string_view path)
{
  // Walk complete components from the outside in: a resource path may
  // itself contain a directory named "http" or "https".
  for (size_t slash = path.find('/'); slash != std::string_view::npos; )
    {
      const size_t end = path.find('/', slash + 1);
      if (end == std::string_view::npos) break;
      if (remote_scheme(path.substr(slash + 1, end - slash - 1)))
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
