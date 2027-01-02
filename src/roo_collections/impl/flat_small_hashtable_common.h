#pragma once

/// @file
/// @brief Shared capacity arithmetic and hash/key policies for flat tables.

#include <assert.h>
#include <inttypes.h>

#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include "roo_backport.h"
#include "roo_backport/string_view.h"
#include "roo_collections/hash.h"
#include "roo_collections/impl/config.h"
#include "roo_collections/small_string.h"

#ifdef ARDUINO
#include <WString.h>

// Adding coparators that migt be missing on some platforms (notably RPI 2040).

inline bool operator==(const ::String& a, roo::string_view b) {
  return roo::string_view(a.c_str(), a.length()) == b;
}

inline bool operator==(roo::string_view a, const String& b) { return (b == a); }

#endif

namespace roo_collections {

// Shared 3/4 occupancy target; the default eleven buckets hold eight entries.
static constexpr float kMaxFillRatio = 3.0f / 4.0f;

namespace impl {

/// Reduces a 32-bit hash using a precomputed reciprocal and nonzero slot count.
/// Returns a word-sized index to avoid narrowing lookup intermediates.
ROO_COLLECTIONS_CONSTEXPR14 uint32_t ReduceFlatSmallHash(uint32_t hash,
                                                         uint32_t reciprocal,
                                                         uint16_t slot_count) {
  uint32_t quotient = (uint64_t{hash} * reciprocal) >> 32;
  uint32_t remainder = hash - quotient * slot_count;
  // The quotient can only underestimate by one, so remainder < 2 * slots.
  // Both remainder and the signed correction fit in int32_t. This selection
  // compiles to a conditional move on ESP32 rather than a correction branch.
  int32_t difference = static_cast<int32_t>(remainder) - slot_count;
  return difference < 0 ? remainder : static_cast<uint32_t>(difference);
}

/// Precomputes capacity metadata for initializing table headers.
/// Owners copy the reciprocal and bucket count into their common base. The
/// bucket count must be nonzero; one denotes the empty-table sentinel.
struct FlatSmallHashtableCapacity {
  /// Precomputes the 32-bit reciprocal for exact division by @p slots.
  constexpr explicit FlatSmallHashtableCapacity(uint16_t slots)
      : reciprocal(UINT32_MAX / slots), slot_count(slots) {}

  /// Reduces a 32-bit hash without division, including the one-slot sentinel.
  ROO_COLLECTIONS_CONSTEXPR14 uint16_t reduceHash(uint32_t hash) const {
    return ReduceFlatSmallHash(hash, reciprocal, slot_count);
  }

  /// Returns the mutable entry limit, retaining the final-capacity exception.
  constexpr uint16_t mutableCapacity() const {
    return slot_count == 65519 ? 64000 : uint32_t(slot_count) * 3u / 4u;
  }

  uint32_t reciprocal;
  uint16_t slot_count;
};

/// Keeps one shared capacity table across translation units, including C++11.
/// Template static members provide shared storage before inline variables are
/// available, and expand each prime into its compile-time reciprocal once.
template <uint16_t... Slots>
struct FlatSmallHashtableCapacityTable {
  static constexpr uint16_t kPrimes[] = {Slots...};

  static constexpr FlatSmallHashtableCapacity kCapacities[] = {
      FlatSmallHashtableCapacity(Slots)...};
};

template <uint16_t... Slots>
constexpr uint16_t FlatSmallHashtableCapacityTable<Slots...>::kPrimes[];

template <uint16_t... Slots>
constexpr FlatSmallHashtableCapacity
    FlatSmallHashtableCapacityTable<Slots...>::kCapacities[];

// Largest primes congruent to 3 mod 4 below 2^(k/8) for k = 1..128.
// Repeated small primes are omitted. One is the no-allocation empty sentinel.
// Immutable tables continue to select their exact prime independently.
using MutableFlatSmallHashtableCapacityTable = FlatSmallHashtableCapacityTable<
    1, 3, 7, 11, 19, 23, 31, 43, 47, 59, 67, 71, 79, 83, 107, 127, 139, 151,
    163, 179, 191, 211, 227, 251, 271, 283, 331, 359, 383, 419, 467, 503, 547,
    607, 659, 719, 787, 859, 919, 1019, 1103, 1187, 1327, 1447, 1579, 1699,
    1871, 2039, 2207, 2423, 2647, 2887, 3119, 3407, 3739, 4091, 4463, 4831,
    5303, 5791, 6311, 6883, 7507, 8191, 8923, 9739, 10607, 11579, 12619, 13763,
    14983, 16363, 17863, 19483, 21247, 23167, 25247, 27551, 30047, 32719, 35731,
    38959, 42491, 46327, 50527, 55103, 60091, 65519>;

static constexpr const auto& kMutableFlatSmallHashtableCapacities =
    MutableFlatSmallHashtableCapacityTable::kCapacities;

}  // namespace impl

static constexpr const auto& kRadkePrimes =
    impl::MutableFlatSmallHashtableCapacityTable::kPrimes;

static constexpr int kRadkePrimeCount =
    sizeof(kRadkePrimes) / sizeof(kRadkePrimes[0]);

// Returns n % kRadkePrimes[idx] using the shared precomputed reciprocal.
ROO_COLLECTIONS_CONSTEXPR14 uint16_t fastmod(uint32_t n, int idx) {
  return impl::kMutableFlatSmallHashtableCapacities[idx].reduceHash(n);
}

// Finds the tightest candidate meeting the 75% target, clamping to the final
// high-occupancy capacity for large hints. All intermediate arithmetic is wide.
ROO_COLLECTIONS_CONSTEXPR14 int initialCapacityIdx(uint16_t size_hint) {
  uint32_t required = (4u * uint32_t(size_hint) + 2u) / 3u;
  int first = 0;
  int last = kRadkePrimeCount - 1;
  while (first < last) {
    int middle = first + (last - first) / 2;
    if (kRadkePrimes[middle] < required) {
      first = middle + 1;
    } else {
      last = middle;
    }
  }
  return first;
}

template <typename InputIt>
inline uint16_t initialCapacityHint(InputIt first, InputIt last,
                                    std::input_iterator_tag) {
  return 8;
}

template <typename ForwardIt>
inline uint16_t initialCapacityHint(ForwardIt first, ForwardIt last,
                                    std::forward_iterator_tag) {
  size_t count = std::distance(first, last);
  if (count > 65535) count = 65535;
  if (count < 8) count = 8;
  return count;
}

template <typename InputIt>
inline uint16_t initialCapacityHint(InputIt first, InputIt last) {
  return initialCapacityHint(
      first, last, typename std::iterator_traits<InputIt>::iterator_category());
}

namespace impl {

template <typename Key>
using EnableIntegralHash =
    typename std::enable_if<std::is_integral<Key>::value ||
                            std::is_enum<Key>::value>::type;

}  // namespace impl

/// Default hash policy; integral and enum keys use a 32-bit integer hash.
template <typename Key, typename Enable = void>
struct DefaultHashFn : public std::hash<Key> {};

/// Hashes integral and enum keys consistently across size_t widths.
/// Keys up to 32 bits use a wrapping multiply. Wider keys multiply each word by
/// a different constant and add the products. Supports constant evaluation in
/// C++14 and later.
template <typename Key>
struct DefaultHashFn<Key, impl::EnableIntegralHash<Key>> {
  /// Hashes @p key after converting its low word to uint32_t.
  ROO_COLLECTIONS_CONSTEXPR14 size_t operator()(Key key) const noexcept {
    const uint32_t low = static_cast<uint32_t>(key);
    if (sizeof(Key) <= sizeof(uint32_t)) {
      return static_cast<uint32_t>(low * UINT32_C(0x9e3779b1));
    }
    const uint32_t high =
        static_cast<uint32_t>(static_cast<uint64_t>(key) >> 32);
    return static_cast<uint32_t>(low * UINT32_C(0x9e3779b1) +
                                 high * UINT32_C(0x85ebca6b));
  }
};

namespace impl {

template <typename HashFn>
struct FlatSmallFingerprintShift : std::integral_constant<unsigned, 0> {};

template <typename Key>
struct FlatSmallFingerprintShift<DefaultHashFn<Key, EnableIntegralHash<Key>>>
    : std::integral_constant<unsigned, 25> {};

/// Encodes the occupied bucket state. Multiplication preserves aligned low
/// bits, so its fingerprint uses the high seven bits of the product.
template <typename HashFn>
constexpr uint8_t FlatSmallOccupiedState(uint32_t hash) {
  return static_cast<uint8_t>(
      ((hash >> FlatSmallFingerprintShift<HashFn>::value) & 0x7F) | 0x80);
}

}  // namespace impl

template <>
struct DefaultHashFn<::roo::string_view> {
  ROO_COLLECTIONS_CONSTEXPR14 size_t operator()(::roo::string_view val) const {
    return Murmur3_32(val.data(), val.size(), 0x92F4E42BUL);
  }
};

template <>
struct DefaultHashFn<std::string> {
  inline size_t operator()(const std::string& val) const {
    return DefaultHashFn<::roo::string_view>()(::roo::string_view(val));
  }
};

template <>
struct DefaultHashFn<const char*> {
  ROO_COLLECTIONS_CONSTEXPR14 size_t operator()(const char* val) const {
    return DefaultHashFn<::roo::string_view>()(::roo::string_view(val));
  }
};

template <size_t N>
struct DefaultHashFn<SmallString<N>> {
  size_t operator()(const SmallString<N>& str) const {
    return DefaultHashFn<::roo::string_view>()(str.view());
  }
};

#ifdef ARDUINO
template <>
struct DefaultHashFn<::String> {
  /// Hashes Arduino string content without copying the string.
  size_t operator()(const ::String& val) const {
    return DefaultHashFn<::roo::string_view>()(
        ::roo::string_view(val.c_str(), val.length()));
  }
};
#endif

struct TransparentStringHashFn {
  // Required to denote a transparent hash.
  using is_transparent = void;

  // Hash operations required to be consistent:
  // a == b => hash(a) == hash(b).

  inline size_t operator()(const std::string& val) const {
    return DefaultHashFn<std::string>()(val);
  }
  ROO_COLLECTIONS_CONSTEXPR14 size_t operator()(const char* val) const {
    return DefaultHashFn<const char*>()(val);
  }
  ROO_COLLECTIONS_CONSTEXPR14 size_t operator()(::roo::string_view val) const {
    return DefaultHashFn<::roo::string_view>()(val);
  }
  template <size_t N>
  inline size_t operator()(const SmallString<N>& val) const {
    return DefaultHashFn<::roo::string_view>()(val.view());
  }

#ifdef ARDUINO
  /// Accepts Arduino string lookups without copying the query.
  size_t operator()(const ::String& val) const {
    return DefaultHashFn<::String>()(val);
  }
#endif
};

struct TransparentEq {
  // Required to denote a transparent comparator.
  using is_transparent = void;

  /// Compares string content directly, avoiding implicit Arduino String copies.
  ROO_COLLECTIONS_CONSTEXPR14 bool operator()(::roo::string_view x,
                                              const char* y) const {
    return x == ::roo::string_view(y);
  }

  /// Compares C strings to views without implicit owning-string conversions.
  ROO_COLLECTIONS_CONSTEXPR14 bool operator()(const char* x,
                                              ::roo::string_view y) const {
    return ::roo::string_view(x) == y;
  }

  template <typename X, typename Y>
  constexpr bool operator()(const X& x, const Y& y) const {
    return x == y;
  }
};

namespace internal {

// std::void_t is available only from C++17 onward.
template <typename...>
using VoidT = void;

}  // namespace internal

template <typename _Func, typename _SfinaeType, typename = void>
struct has_is_transparent {};

template <typename _Func, typename _SfinaeType>
struct has_is_transparent<_Func, _SfinaeType,
                          internal::VoidT<typename _Func::is_transparent>> {
  typedef void type;
};

template <typename _Func, typename _SfinaeType>
using has_is_transparent_t =
    typename has_is_transparent<_Func, _SfinaeType>::type;

// For maps, where Key == Entry.
template <typename Entry>
struct DefaultKeyFn {
  constexpr const Entry& operator()(const Entry& entry) const { return entry; }
};

/// Extracts the lookup key from a map entry.
template <typename Key, typename Value>
struct MapKeyFn {
  /// Returns the entry's key without copying it.
  constexpr const Key& operator()(const std::pair<Key, Value>& entry) const {
    return entry.first;
  }
};

}  // namespace roo_collections
