#pragma once

/// @file
/// @brief Fixed-capacity mutable tables with inline storage.
/// @ingroup roo_collections

#include <array>
#include <initializer_list>
#include <utility>

#include "roo_collections/impl/radke_prime.h"
#include "roo_collections/mutable_flat_small_hashtable.h"

namespace roo_collections {

/// Stores entries and bucket states inside the owner, with no table allocation.
/// @p N is the minimum capacity, rounded up to a prime congruent to 3 modulo
/// 4. Every bucket can hold an entry. Zero requests an always-empty table.
/// Entries must support default construction and move assignment. Their
/// operations and those of the policies can allocate independently.
/// Copies and moves cost O(capacity). Erasure preserves other entries'
/// addresses.
template <typename Entry, typename Key, size_t N,
          typename HashFn = DefaultHashFn<Key>,
          typename KeyFn = DefaultKeyFn<Entry>,
          typename KeyCmpFn = std::equal_to<Key>>
class InlineFlatSmallHashtable
    : public MutableFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn> {
  using Base = MutableFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn>;
  using State = typename Base::State;
  static_assert(N <= 65519,
                "Inline table exceeds the largest 16-bit Radke prime");

 public:
  using typename Base::Iterator;

  /// Exact number of usable buckets, including all rounding slack.
  static constexpr uint16_t kCapacity = N == 0 ? 0 : impl::NextRadkePrime16(N);

  /// Creates an empty table with @p hash_fn, @p key_fn and @p key_cmp_fn.
  InlineFlatSmallHashtable(HashFn hash_fn = HashFn(), KeyFn key_fn = KeyFn(),
                           KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Base(hash_fn, key_fn, key_cmp_fn) {
    bindStorage();
  }

  /// Inserts the range [@p first, @p last), keeping the first entry for
  /// each key. Aborts when distinct keys exceed capacity.
  template <typename InputIt>
  InlineFlatSmallHashtable(InputIt first, InputIt last,
                           HashFn hash_fn = HashFn(), KeyFn key_fn = KeyFn(),
                           KeyCmpFn key_cmp_fn = KeyCmpFn())
      : InlineFlatSmallHashtable(hash_fn, key_fn, key_cmp_fn) {
    for (; first != last; ++first) insert(*first);
  }

  /// Inserts @p init in order. Aborts when distinct keys exceed capacity.
  InlineFlatSmallHashtable(std::initializer_list<Entry> init,
                           HashFn hash_fn = HashFn(), KeyFn key_fn = KeyFn(),
                           KeyCmpFn key_cmp_fn = KeyCmpFn())
      : InlineFlatSmallHashtable(init.begin(), init.end(), hash_fn, key_fn,
                                 key_cmp_fn) {}

  /// Copies @p other into independent inline arrays.
  InlineFlatSmallHashtable(const InlineFlatSmallHashtable& other)
      : Base(other.hash_fn_, other.key_fn_, other.key_cmp_fn_),
        entries_(other.entries_),
        inline_states_(other.inline_states_) {
    bindStorage();
    copyCounts(other);
  }

  /// Moves the contents of @p other and leaves it empty with the same capacity.
  InlineFlatSmallHashtable(InlineFlatSmallHashtable&& other)
      : Base(std::move(other.hash_fn_), std::move(other.key_fn_),
             std::move(other.key_cmp_fn_)),
        entries_(std::move(other.entries_)),
        inline_states_(other.inline_states_) {
    bindStorage();
    copyCounts(other);
    other.clear();
  }

  /// Copies @p other while preserving this object's live base references.
  InlineFlatSmallHashtable& operator=(const InlineFlatSmallHashtable& other) {
    if (this != &other) {
      this->hash_fn_ = other.hash_fn_;
      this->key_fn_ = other.key_fn_;
      this->key_cmp_fn_ = other.key_cmp_fn_;
      entries_ = other.entries_;
      inline_states_ = other.inline_states_;
      copyCounts(other);
    }
    return *this;
  }

  /// Moves @p other into this object's arrays and leaves the source empty.
  InlineFlatSmallHashtable& operator=(InlineFlatSmallHashtable&& other) {
    if (this != &other) {
      this->hash_fn_ = std::move(other.hash_fn_);
      this->key_fn_ = std::move(other.key_fn_);
      this->key_cmp_fn_ = std::move(other.key_cmp_fn_);
      entries_ = std::move(other.entries_);
      inline_states_ = other.inline_states_;
      copyCounts(other);
      other.clear();
    }
    return *this;
  }

  /// Inserts @p val unless its key exists. Returns the entry and whether it
  /// was inserted. Aborts when a new key would exceed capacity.
  std::pair<Iterator, bool> insert(Entry val) {
    return this->template insertImpl<true>(
        val, []() -> std::pair<Iterator, bool> { std::abort(); });
  }

  /// Tries to insert @p val. Returns {existing, false} for a duplicate and
  /// {end(), false} without changing a full table for a missing key.
  std::pair<Iterator, bool> try_insert(Entry val) {
    return this->template insertImpl<true>(
        val, [this]() { return std::make_pair(this->end(), false); });
  }

 private:
  // The shared header always refers to this owner, even after a move.
  void bindStorage() {
    this->slot_count_ = N == 0 ? 1 : kCapacity;
    this->resize_threshold_ = kCapacity;
    this->reciprocal_ = UINT32_MAX / (N == 0 ? 1 : kCapacity);
    this->buffer_ = entries_.data();
    this->states_ = N == 0 ? &this->dummy_empty_state_ : inline_states_.data();
  }

  // Preserve tombstones and the first eight buckets' iteration bitmap.
  void copyCounts(const InlineFlatSmallHashtable& source) {
    this->used_ = source.used_;
    this->erased_ = source.erased_;
    this->dummy_empty_state_ = source.dummy_empty_state_;
  }

  std::array<Entry, kCapacity> entries_{};
  std::array<State, kCapacity> inline_states_{};
};

template <typename Entry, typename Key, size_t N, typename HashFn,
          typename KeyFn, typename KeyCmpFn>
constexpr uint16_t
    InlineFlatSmallHashtable<Entry, Key, N, HashFn, KeyFn, KeyCmpFn>::kCapacity;

}  // namespace roo_collections
