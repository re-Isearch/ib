#pragma once

// The fixtures contain UTF-8 bytes, not a separate character type.
// In C++20 u8 literals use char8_t; preserve their bytes when passing
// them to IB's char-based interfaces (also valid in C++17).
inline const char *utf8_bytes(const char *text)
{
  return text;
}
#if defined(__cpp_char8_t)
inline const char *utf8_bytes(const char8_t *text)
{
  return reinterpret_cast<const char *>(text);
}
#endif
