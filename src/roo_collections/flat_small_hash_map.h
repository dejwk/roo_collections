#pragma once

/// @file
/// @brief Mutable flat hash map built on FlatSmallHashtable.
/// @ingroup roo_collections

#include <string>
#include <utility>

#include "roo_collections/flat_small_hashtable.h"
#include "roo_collections/impl/flat_small_hash_map_base.h"

namespace roo_collections {

/// @brief Flat, memory-conscious hash map optimized for small collections.
///
/// Uses `FlatSmallHashtable` as the underlying storage and provides a map-like
/// interface over key-value pairs.
///
/// @tparam Key Key type.
/// @tparam Value Mapped value type.
/// @tparam HashFn Hash function type.
/// @tparam KeyCmpFn Key equality predicate type.
template <typename Key, typename Value, typename HashFn = DefaultHashFn<Key>,
          typename KeyCmpFn = std::equal_to<Key>>
class FlatSmallHashMap
    : public impl::FlatSmallHashMapBase<FlatSmallHashtable<
          std::pair<Key, Value>, Key, HashFn, MapKeyFn<Key, Value>, KeyCmpFn>> {
  using Map = impl::FlatSmallHashMapBase<FlatSmallHashtable<
      std::pair<Key, Value>, Key, HashFn, MapKeyFn<Key, Value>, KeyCmpFn>>;

 public:
  using Map::Map;

  /// @brief Creates a hash map with capacity for approximately `size_hint`
  /// elements without rehashing.
  /// @param size_hint Expected number of inserted items.
  FlatSmallHashMap(uint16_t size_hint, HashFn hash_fn = HashFn(),
                   KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Map(size_hint, hash_fn, MapKeyFn<Key, Value>(), key_cmp_fn) {}
};

/// @brief String-specialized flat hash map with heterogeneous lookup support.
///
/// Accepts `std::string`, `const char*`, `roo::string_view`, and Arduino
/// `String` (when available) for lookup operations.
template <typename Value>
using FlatSmallStringHashMap =
    FlatSmallHashMap<std::string, Value, TransparentStringHashFn,
                     TransparentEq>;

}  // namespace roo_collections
