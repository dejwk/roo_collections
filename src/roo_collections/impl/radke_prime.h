#pragma once

/// @file
/// @brief Compile-time bucket selection shared by fixed-size flat tables.

#include <stdint.h>

namespace roo_collections {
namespace impl {

/// Tests odd divisors through sqrt(n). The 16-bit range limits recursion
/// to 128 calls, allowing constant evaluation even in C++11.
constexpr bool HasNoOddDivisor(uint16_t n, uint32_t divisor) {
  return divisor * divisor > n ||
         (n % divisor != 0 && HasNoOddDivisor(n, divisor + 2));
}

/// Tests primality across the full 16-bit range.
constexpr bool IsPrime16(uint16_t n) {
  return n == 2 || (n > 2 && (n & 1u) != 0 && HasNoOddDivisor(n, 3));
}

/// Finds the smallest prime congruent to 3 modulo 4 at least @p minimum.
/// Setting both low bits rounds up to the first candidate. Keep the search
/// wide so advancing past 65535 returns zero without wrapping.
constexpr uint16_t NextRadkePrime16(uint32_t minimum) {
  return minimum > UINT16_MAX ? 0
         : IsPrime16(static_cast<uint16_t>(minimum | 3u))
             ? static_cast<uint16_t>(minimum | 3u)
             : NextRadkePrime16((minimum | 3u) + 4u);
}

}  // namespace impl
}  // namespace roo_collections
