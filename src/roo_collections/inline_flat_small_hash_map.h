#pragma once

/// @file
/// @brief Mutable flat hash map built on InlineFlatSmallHashtable.
/// @ingroup roo_collections

#include <utility>

#include "roo_collections/impl/flat_small_hash_map_base.h"
#include "roo_collections/inline_flat_small_hashtable.h"

namespace roo_collections {

/// Stores at least @p N key-value pairs inline. Capacity rounds up to a
/// Radke prime. Use try_insert, try_emplace or try_insert_or_assign for
/// recoverable overflow. Keys, values and policies can allocate independently.
template <typename Key, typename Value, size_t N,
          typename HashFn = DefaultHashFn<Key>,
          typename KeyCmpFn = std::equal_to<Key>>
class InlineFlatSmallHashMap
    : public impl::FlatSmallHashMapBase<
          InlineFlatSmallHashtable<std::pair<Key, Value>, Key, N, HashFn,
                                   MapKeyFn<Key, Value>, KeyCmpFn>> {
  using Map = impl::FlatSmallHashMapBase<InlineFlatSmallHashtable<
      std::pair<Key, Value>, Key, N, HashFn, MapKeyFn<Key, Value>, KeyCmpFn>>;

 public:
  using Map::Map;
};

}  // namespace roo_collections
