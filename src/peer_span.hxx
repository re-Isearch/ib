#ifndef IB_PEER_SPAN_HXX
#define IB_PEER_SPAN_HXX

#include "opobj.hxx"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

// Keep the decimal argument as well as the historical FLOAT metric: byte
// distances can exceed FLOAT's exact integer range, and explicit zero must
// remain distinguishable from an unbounded PEER.
inline bool ParsePeerByteSpan(const STRING& text, GPTYPE *span)
{
  if (text.IsEmpty()) return false;
  GPTYPE value = 0;
  const GPTYPE limit = std::numeric_limits<GPTYPE>::max();
  for (size_t i = 0; i < text.GetLength(); ++i)
    {
      const unsigned char ch = text.c_str()[i];
      if (ch < '0' || ch > '9') return false;
      const GPTYPE digit = ch - '0';
      if (value > (limit - digit) / 10) return false;
      value = value * 10 + digit;
    }
  if (span) *span = value;
  return true;
}

// Defined in operator.cxx with strict floating-point semantics. The
// non-finite case is part of the public query-operator contract.
bool HasPeerByteSpan(const OPOBJ& op);
bool GetPeerByteSpan(const OPOBJ& op, GPTYPE *span);

#endif
