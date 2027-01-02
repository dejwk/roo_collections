#pragma once

/// @file
/// @brief Shared mutation and probing for heap and inline owners.

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "roo_collections/read_only_flat_small_hashtable.h"

namespace roo_collections {

/// Provides mutable iteration, lookup and erasure independent of storage.
/// Borrow this base by reference. Concrete owners control insertion, storage
/// lifetime and rebinding. Owners must outlive their iterators and references.
template <typename Entry, typename Key, typename HashFn = DefaultHashFn<Key>,
          typename KeyFn = DefaultKeyFn<Entry>,
          typename KeyCmpFn = std::equal_to<Key>>
class MutableFlatSmallHashtable
    : public ReadOnlyFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn> {
 protected:
  using ReadOnly =
      ReadOnlyFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn>;
  using State = typename ReadOnly::State;
  using ReadOnly::buffer_;
  using ReadOnly::DELETED;
  using ReadOnly::dummy_empty_state_;
  using ReadOnly::EMPTY;
  using ReadOnly::erased_;
  using ReadOnly::hash_fn_;
  using ReadOnly::key_cmp_fn_;
  using ReadOnly::key_fn_;
  using ReadOnly::reciprocal_;
  using ReadOnly::reduceHash;
  using ReadOnly::resize_threshold_;
  using ReadOnly::slot_count_;
  using ReadOnly::states_;
  using ReadOnly::used_;

 public:
  using read_only_type = ReadOnly;
  using ConstIterator = typename ReadOnly::ConstIterator;
  using ReadOnly::capacity;
  using ReadOnly::empty;
  using ReadOnly::find;
  using ReadOnly::ht_len;
  using ReadOnly::size;
  using ReadOnly::operator==;
  using ReadOnly::operator!=;

  /// @brief Mutable forward iterator.
  class Iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using difference_type = std::ptrdiff_t;
    using value_type = Entry;
    using pointer = Entry*;
    using reference = Entry&;

    /// Creates a singular iterator.
    Iterator() : Iterator(nullptr, 0) {}

    /// Returns the current entry.
    Entry& operator*() { return ht_->buffer_[pos_]; }

    /// Returns the address of the current entry.
    Entry* operator->() { return &ht_->buffer_[pos_]; }

    /// Borrows the same position through the const interface.
    operator ConstIterator() const { return ConstIterator(ht_, pos_); }

    /// Advances to the next occupied bucket.
    Iterator& operator++() {
      pos_ = ht_->nextOccupiedBucket(pos_ + 1);
      return *this;
    }

    /// Advances and returns the previous position.
    Iterator operator++(int n) {
      Iterator itr = *this;
      operator++();
      return itr;
    }

    /// Compares owner identity and position.
    bool operator==(const Iterator& other) const {
      return ht_ == other.ht_ && pos_ == other.pos_;
    }

    /// Returns whether two positions differ.
    bool operator!=(const Iterator& other) const {
      return ht_ != other.ht_ || pos_ != other.pos_;
    }

   private:
    friend class MutableFlatSmallHashtable;

    Iterator(MutableFlatSmallHashtable* ht, uint32_t pos)
        : ht_(ht), pos_(pos) {}

    MutableFlatSmallHashtable* ht_;
    // Use a machine-word index to avoid narrowing each increment on ESP32.
    uint32_t pos_;
  };

  using key_type = Key;
  using value_type = Entry;
  using hasher = HashFn;
  using key_equal = KeyCmpFn;
  using iterator = Iterator;
  using const_iterator = ConstIterator;

  using ReadOnly::begin;
  using ReadOnly::end;

  /// @brief Returns a mutable iterator to the first element.
  Iterator begin() {
    uint16_t pos = this->nextOccupiedBucket(0);
    return Iterator(this, pos);
  }

  /// @brief Returns iterator past the end.
  Iterator end() { return Iterator(this, ht_len()); }

  /// Removes @p key and returns whether it was present.
  bool erase(const Key& key) { return eraseAt(lookup(key).pos_); }

  /// Removes a heterogeneous @p key using transparent policies.
  template <typename K, typename = has_is_transparent_t<HashFn, K>,
            typename = has_is_transparent_t<KeyCmpFn, K>>
  bool erase(const K& key) {
    return eraseAt(lookup(key).pos_);
  }

  /// Erases a mutable iterator without selecting heterogeneous key lookup.
  Iterator erase(const Iterator& itr) { return erase(ConstIterator(itr)); }

  /// @brief Removes the entry at `itr` and returns iterator to the next entry.
  Iterator erase(const ConstIterator& itr) {
    if (itr == end()) return end();
    Iterator next(this, itr.pos_);
    ++next;
    eraseAt(itr.pos_);
    return next;
  }

  /// @brief Removes all entries while preserving current allocated capacity.
  void clear() {
    if (used_ == 0) return;
    std::fill(&states_[0], &states_[ht_len()], State(EMPTY));
    // Assign fresh entries individually to support move-only values.
    for (size_t i = 0; i < ht_len(); ++i) {
      buffer_[i] = Entry();
    }
    used_ = 0;
    erased_ = 0;
    dummy_empty_state_ = 0;
  }

 protected:
  using ReadOnly::ReadOnly;

  MutableFlatSmallHashtable(const MutableFlatSmallHashtable&) = delete;

  MutableFlatSmallHashtable& operator=(const MutableFlatSmallHashtable&) =
      delete;

  ~MutableFlatSmallHashtable() = default;

  // Keep the common insertion path independent of allocation and of the
  // inline array length. The owner handles the rare growth or failure case.
  template <bool Fixed, typename SlowPath>
  std::pair<Iterator, bool> insertImpl(Entry& val, SlowPath slow_path) {
    // The argument owns the entry until placement, so borrowing avoids a
    // second owning-key copy (and allocation for std::string keys).
    const Key& key = key_fn_(val);
    uint32_t hash = hash_fn_(key);
    uint16_t pos = reduceHash(hash);
    const State fingerprint =
        static_cast<State>(impl::FlatSmallOccupiedState<HashFn>(hash));
    if (states_[pos] == EMPTY && used_ < resize_threshold_) {
      placeAt(pos, val, fingerprint);
      return {Iterator(this, pos), true};
    }
    const uint16_t cap = ht_len();
    uint16_t deleted = cap;
    internal::FlatSmallHashtableProbe probe(pos, cap);
    while (states_[pos] != EMPTY) {
      if (states_[pos] == fingerprint &&
          key_cmp_fn_(key_fn_(buffer_[pos]), key)) {
        return {Iterator(this, pos), false};
      }
      if (states_[pos] == DELETED && deleted == cap) deleted = pos;
      if (Fixed && probe.atLastBucket()) break;
      probe.advance();
      pos = probe.position();
    }
    // Probe through tombstones before reusing one: an equal key may follow it.
    if (deleted != cap) pos = deleted;

    if (size() >= resize_threshold_ ||
        (!Fixed && states_[pos] == EMPTY && used_ >= tombstoneLimit())) {
      return slow_path();
    }
    assert(states_[pos] == EMPTY || states_[pos] == DELETED);
    placeAt(pos, val, fingerprint);
    return {Iterator(this, pos), true};
  }

  /// Finds the mutable bucket, preserving non-const lookup policies.
  template <bool MayBeFull = true, typename K>
  Iterator lookup(const K& key) {
    uint32_t hash = hash_fn_(key);
    uint32_t pos = internal::FindFlatSmallBucket<MayBeFull>(
        buffer_, states_, ht_len(), reduceHash(hash),
        impl::FlatSmallOccupiedState<HashFn>(hash), key, key_fn_, key_cmp_fn_);
    return Iterator(this, pos);
  }

  /// Places an absent key, distinguishing a recycled tombstone from new use.
  void placeAt(uint16_t pos, Entry& val, State fingerprint) {
    bool recycled = states_[pos] == DELETED;
    buffer_[pos] = std::move(val);
    states_[pos] = fingerprint;
    if (pos < 8) dummy_empty_state_ |= uint16_t{1} << pos;
    if (recycled) {
      --erased_;
    } else {
      ++used_;
    }
  }

 private:
  // Retain tombstones so searches can reach displaced entries. The last
  // erasure can discard the entire chain without touching entry storage.
  bool eraseAt(uint32_t pos) {
    if (pos == ht_len()) return false;
    buffer_[pos] = Entry();
    if (used_ == 1) {
      // A singleton with no tombstones needs only one state reset.
      states_[pos] = EMPTY;
      dummy_empty_state_ = EMPTY;
      used_ = 0;
      return true;
    }
    if (pos < 8) dummy_empty_state_ &= ~(uint16_t{1} << pos);
    states_[pos] = DELETED;
    ++erased_;
    if (empty()) {
      std::fill_n(states_, ht_len(), State(EMPTY));
      used_ = 0;
      erased_ = 0;
    }
    return true;
  }

  /// Lets tombstones occupy about half the spare buckets before compaction.
  /// Retaining an empty bucket guarantees that absent-key lookup terminates.
  uint16_t tombstoneLimit() const {
    uint32_t cap = ht_len();
    return std::min<uint32_t>(cap - 1, (resize_threshold_ + cap + 1) / 2);
  }
};

}  // namespace roo_collections
