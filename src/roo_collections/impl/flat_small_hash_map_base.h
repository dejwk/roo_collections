#pragma once

/// @file
/// @brief Map operations shared by both mutable table owners.
/// @ingroup roo_collections

#include <cassert>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>

#include "roo_collections/read_only_flat_small_hash_map.h"

namespace roo_collections {

template <typename Key, typename T>
struct KeyCovert {
  Key operator()(const T& val) const { return Key(val); }
};

template <>
struct KeyCovert<std::string, ::roo::string_view> {
  std::string operator()(const ::roo::string_view& val) const {
    return std::string(val.data(), val.size());
  }
};

namespace impl {

/// Adds mapped-value access and checked mutation to a table of pairs.
template <typename Table>
class FlatSmallHashMapBase : public Table {
  using Key = typename Table::key_type;
  using Value = typename Table::value_type::second_type;
  using HashFn = typename Table::hasher;
  using KeyCmpFn = typename Table::key_equal;

 public:
  using mapped_type = Value;
  using Base = Table;
  using key_type = typename Base::key_type;
  using value_type = typename Base::value_type;
  using hasher = typename Base::hasher;
  using key_equal = typename Base::key_equal;
  using iterator = typename Base::iterator;
  using const_iterator = typename Base::const_iterator;

  /// Creates an empty map with @p hash_fn and @p key_cmp_fn.
  FlatSmallHashMapBase(HashFn hash_fn = HashFn(),
                       KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Base(hash_fn, MapKeyFn<Key, Value>(), key_cmp_fn) {}

  /// Creates a map from [@p first, @p last). Aborts on storage exhaustion.
  template <typename InputIt>
  FlatSmallHashMapBase(InputIt first, InputIt last, HashFn hash_fn = HashFn(),
                       KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Base(first, last, hash_fn, MapKeyFn<Key, Value>(), key_cmp_fn) {}

  /// Creates a map from @p init. Aborts on storage exhaustion.
  FlatSmallHashMapBase(std::initializer_list<value_type> init,
                       HashFn hash_fn = HashFn(),
                       KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Base(init, hash_fn, MapKeyFn<Key, Value>(), key_cmp_fn) {}

  /// Returns the existing value for @p key or inserts a default value.
  /// Returns nullptr on storage exhaustion. Entry operations can allocate
  /// independently and must succeed.
  Value* try_emplace(const Key& key) {
    auto it = this->lookup(key);
    if (it != this->end()) return std::addressof(it->second);
    it = this->try_insert(std::make_pair(key, Value())).first;
    return it == this->end() ? nullptr : std::addressof(it->second);
  }

  /// Sets @p key to @p value, returning false only when a new entry cannot
  /// fit. Existing keys can always be updated in a full table.
  bool try_insert_or_assign(const Key& key, Value value) {
    auto it = this->lookup(key);
    if (it == this->end()) {
      return this->try_insert(std::make_pair(key, std::move(value))).second;
    }
    it->second = std::move(value);
    return true;
  }

  /// @brief Returns a const reference to the mapped value for `key`.
  ///
  /// Asserts in debug builds if `key` is not present.
  const Value& at(const Key& key) const {
    auto it = this->find(key);
    assert(it != this->end());
    return (*it).second;
  }

  /// @brief Returns a const reference to the mapped value for `key`.
  ///
  /// Heterogeneous overload enabled for transparent hash/equality functions.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  const Value& at(const K& key) const {
    auto it = this->find(key);
    assert(it != this->end());
    return (*it).second;
  }

  /// @brief Returns a mutable reference to the mapped value for `key`.
  ///
  /// Asserts in debug builds if `key` is not present.
  Value& at(const Key& key) {
    auto it = this->lookup(key);
    assert(it != this->end());
    return (*it).second;
  }

  /// @brief Returns a mutable reference to the mapped value for `key`.
  ///
  /// Heterogeneous overload enabled for transparent hash/equality functions.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  Value& at(const K& key) {
    auto it = this->lookup(key);
    assert(it != this->end());
    return (*it).second;
  }

  /// @brief Finds `key` and returns an iterator to the entry, or `end()`.
  typename Base::Iterator find(const Key& key) { return Base::lookup(key); }

  /// @brief Heterogeneous lookup overload of `find`.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  typename Base::Iterator find(const K& key) {
    return Base::lookup(key);
  }

  /// @brief Finds `key` and returns a const iterator to the entry, or
  /// `end()`.
  typename Base::ConstIterator find(const Key& key) const {
    return Base::find(key);
  }

  /// @brief Heterogeneous const lookup overload of `find`.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  typename Base::ConstIterator find(const K& key) const {
    return Base::find(key);
  }

  /// @brief Returns a const reference to the value for `key`.
  const Value& operator[](const Key& key) const { return at(key); }

  /// @brief Heterogeneous const lookup overload of `operator[]`.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  const Value& operator[](const K& key) const {
    return at(key);
  }

  /// @brief Returns a mutable reference to the value for `key`.
  ///
  /// Inserts a default-constructed value when `key` is not present.
  /// Aborts on storage exhaustion.
  Value& operator[](const Key& key) {
    auto it = this->lookup(key);
    if (it == this->end()) {
      return (*this->insert(std::make_pair(key, Value())).first).second;
    } else {
      return (*it).second;
    }
  }

  /// @brief Heterogeneous mutable overload of `operator[]`.
  ///
  /// Inserts a default-constructed value when `key` is not present.
  /// Aborts on storage exhaustion.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  Value& operator[](const K& key) {
    auto it = this->lookup(key);
    if (it == this->end()) {
      return (*this->insert(std::make_pair(KeyCovert<Key, K>()(key), Value()))
                   .first)
          .second;
    } else {
      return (*it).second;
    }
  }

 protected:
  /// Supplies the size-hint constructor only to the dynamic owner.
  FlatSmallHashMapBase(uint16_t size_hint, HashFn hash_fn,
                       MapKeyFn<Key, Value> key_fn, KeyCmpFn key_cmp_fn)
      : Base(size_hint, hash_fn, key_fn, key_cmp_fn) {}
};

}  // namespace impl
}  // namespace roo_collections
