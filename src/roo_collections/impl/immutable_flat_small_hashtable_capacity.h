#pragma once

/// @file
/// @brief Compile-time bucket selection for immutable flat tables.

#include "roo_collections/impl/flat_small_hashtable_common.h"
#include "roo_collections/impl/radke_prime.h"

namespace roo_collections {
namespace impl {

/// Selects fixed storage from the entry count without runtime prime search.
/// Targets at most 75% occupancy. Counts above 49139 deliberately retain the
/// existing 64000-entry exception in 65519 buckets; empty tables use one slot.
template <size_t N>
struct ImmutableFlatSmallHashtableCapacity {
  static_assert(N <= 64000, "Immutable table exceeds maximum supported size");
  static constexpr uint32_t kRequiredSlots = (4u * uint32_t(N) + 2u) / 3u;
  static constexpr uint16_t kMaximumSlots = 65519;
  static constexpr uint16_t kSlotCount =
      N == 0
          ? 1
          : NextRadkePrime16(kRequiredSlots > kMaximumSlots ? kMaximumSlots
                                                            : kRequiredSlots);
  static_assert(kSlotCount != 0, "Required capacity exceeds 16-bit range");
  static_assert(kSlotCount > N, "Immutable tables require an empty bucket");
  static constexpr FlatSmallHashtableCapacity kValue{kSlotCount};
};

}  // namespace impl
}  // namespace roo_collections
