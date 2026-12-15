#pragma once

/// @file
/// @brief Mutable flat hash sets with inline storage.
/// @ingroup roo_collections

#include "roo_collections/inline_flat_small_hashtable.h"

namespace roo_collections {

/// Stores at least @p N keys inline. Use try_insert for recoverable overflow.
template <typename Key, size_t N, typename HashFn = DefaultHashFn<Key>,
          typename KeyCmpFn = std::equal_to<Key>>
using InlineFlatSmallHashSet =
    InlineFlatSmallHashtable<Key, Key, N, HashFn, DefaultKeyFn<Key>, KeyCmpFn>;

}  // namespace roo_collections
