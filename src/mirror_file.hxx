// Commit a cache file only after a successful complete write. Keep an
// existing cached representation intact when a retrieval fails.
#ifndef IB_MIRROR_FILE_HXX
#define IB_MIRROR_FILE_HXX
#include "mirror_path.hxx"
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace ib_mirror {
class CacheFile {
  std::string dest, temporary;
  FILE* stream = nullptr;
public:
  CacheFile(std::string_view root, std::string_view destination): dest(destination)
  {
    if (!contained_path(root, destination)) return;
    temporary = dest + ".tmp.XXXXXX";
    const int fd = mkstemp(temporary.data());
    if (fd < 0) { temporary.clear(); return; }
    stream = fdopen(fd, "wb");
    if (!stream) { close(fd); std::remove(temporary.c_str()); temporary.clear(); }
  }
  CacheFile(const CacheFile&) = delete;
  CacheFile& operator=(const CacheFile&) = delete;
  ~CacheFile()
  {
    if (stream) std::fclose(stream);
    if (!temporary.empty()) std::remove(temporary.c_str());
  }
  FILE* get() const { return stream; }
  bool commit()
  {
    if (!stream) return false;
    bool ok = std::fflush(stream) == 0 && !std::ferror(stream);
    if (std::fclose(stream) != 0) ok = false;
    stream = nullptr;
    if (!ok || std::rename(temporary.c_str(), dest.c_str()) != 0) return false;
    temporary.clear();
    return true;
  }
};
} // namespace ib_mirror
#endif
