#pragma once

/// @file
/// @brief Flat, memory-conscious hash table implementation.
/// @ingroup roo_collections

#include <algorithm>
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <new>
#include <utility>

#include "roo_collections/mutable_flat_small_hashtable.h"

namespace roo_collections {

namespace impl {

template <typename Entry>
struct FlatSmallDirectCopy : std::false_type {};

// std::pair value-initializes both fields in every slot. These pairs can be
// copy-constructed without first initializing an array and assigning to it.
template <typename Key, typename Value>
struct FlatSmallDirectCopy<std::pair<Key, Value>>
    : std::integral_constant<bool, std::is_trivial<Key>::value &&
                                       std::is_trivial<Value>::value> {};

template <typename Entry>
struct FlatSmallCanReuseCopyStorage : std::false_type {};

// Check the fields because std::pair copy assignment is not always declared
// noexcept, even when its two field assignments cannot throw.
template <typename Key, typename Value>
struct FlatSmallCanReuseCopyStorage<std::pair<Key, Value>>
    : std::integral_constant<
          bool, FlatSmallDirectCopy<std::pair<Key, Value>>::value &&
                    std::is_nothrow_copy_assignable<Key>::value &&
                    std::is_nothrow_copy_assignable<Value>::value> {};

}  // namespace impl

/// @brief Flat, memory-conscious hash table optimized for small collections.
///
/// Uses open addressing with quadratic probing and stores entries in contiguous
/// arrays for low overhead. Maximum supported size is approximately 64k
/// elements.
///
/// @tparam Entry Stored entry type.
/// @tparam Key Key type used for lookup.
/// @tparam HashFn Hash function.
/// @tparam KeyFn Extracts a key from an entry.
/// @tparam KeyCmpFn Key equality predicate.
template <typename Entry, typename Key, typename HashFn = DefaultHashFn<Key>,
          typename KeyFn = DefaultKeyFn<Entry>,
          typename KeyCmpFn = std::equal_to<Key>>
class FlatSmallHashtable
    : public MutableFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn> {
  using Base = MutableFlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn>;
  using State = typename Base::State;
  using Base::buffer_;
  using Base::dummy_empty_state_;
  using Base::EMPTY;
  using Base::erased_;
  using Base::hash_fn_;
  using Base::key_cmp_fn_;
  using Base::key_fn_;
  using Base::placeAt;
  using Base::reciprocal_;
  using Base::reduceHash;
  using Base::resize_threshold_;
  using Base::slot_count_;
  using Base::states_;
  using Base::used_;

 public:
  using Base::capacity;
  using Base::empty;
  using Base::ht_len;
  using Base::size;
  using typename Base::Iterator;

  /// Inserts [@p first, @p last) in order. Aborts on storage exhaustion.
  template <typename InputIt>
  FlatSmallHashtable(InputIt first, InputIt last, HashFn hash_fn = HashFn(),
                     KeyFn key_fn = KeyFn(), KeyCmpFn key_cmp_fn = KeyCmpFn())
      : FlatSmallHashtable(initialCapacityHint(first, last), hash_fn, key_fn,
                           key_cmp_fn) {
    for (auto it = first; it != last; ++it) {
      insert(*it);
    }
  }

  /// Inserts @p init in order. Aborts on storage exhaustion.
  FlatSmallHashtable(std::initializer_list<Entry> init,
                     HashFn hash_fn = HashFn(), KeyFn key_fn = KeyFn(),
                     KeyCmpFn key_cmp_fn = KeyCmpFn())
      : FlatSmallHashtable(init.begin(), init.end(), hash_fn, key_fn,
                           key_cmp_fn) {}

  /// Creates an empty table with default capacity. Aborts on allocation
  /// failure.
  FlatSmallHashtable(HashFn hash_fn = HashFn(), KeyFn key_fn = KeyFn(),
                     KeyCmpFn key_cmp_fn = KeyCmpFn())
      : FlatSmallHashtable(8, hash_fn, key_fn, key_cmp_fn) {}

  /// @brief Constructs an empty table sized for `size_hint` elements.
  /// Chooses the smallest capacity accommodating the hint. Aborts on allocation
  /// failure.
  /// @param size_hint Expected number of items.
  FlatSmallHashtable(uint16_t size_hint, HashFn hash_fn = HashFn(),
                     KeyFn key_fn = KeyFn(), KeyCmpFn key_cmp_fn = KeyCmpFn())
      : Base(hash_fn, key_fn, key_cmp_fn) {
    if (size_hint == 0) {
      resetToEmptySentinel();
    } else if (!tryInitialize(initialCapacityIdx(size_hint))) {
      std::abort();
    }
  }

  /// Transfers storage from @p other, leaving its read-only base empty.
  FlatSmallHashtable(FlatSmallHashtable&& other)
      : Base(std::move(other.hash_fn_), std::move(other.key_fn_),
             std::move(other.key_cmp_fn_)) {
    dummy_empty_state_ = other.dummy_empty_state_;
    reciprocal_ = other.reciprocal_;
    slot_count_ = other.slot_count_;
    used_ = other.used_;
    erased_ = other.erased_;
    resize_threshold_ = other.resize_threshold_;
    buffer_ = other.buffer_;
    states_ = ht_len() > 1 ? other.states_ : &dummy_empty_state_;
    other.resetToEmptySentinel();
  }

  /// Copies @p other into new storage. Aborts on allocation failure.
  FlatSmallHashtable(const FlatSmallHashtable& other)
      : Base(other.hash_fn_, other.key_fn_, other.key_cmp_fn_) {
    dummy_empty_state_ = other.dummy_empty_state_;
    reciprocal_ = other.reciprocal_;
    slot_count_ = other.slot_count_;
    used_ = other.used_;
    erased_ = other.erased_;
    resize_threshold_ = other.resize_threshold_;
    Storage storage(ht_len());
    storage.copy(other);
    adopt(storage);
  }

  /// @brief Destructor.
  ~FlatSmallHashtable() { Storage::destroy(buffer_, ht_len()); }

  /// Transfers storage and resets the source owner's live read-only base.
  FlatSmallHashtable& operator=(FlatSmallHashtable&& other) {
    if (this != &other) {
      Storage::destroy(buffer_, ht_len());
      resetToEmptySentinel();
      hash_fn_ = std::move(other.hash_fn_);
      key_fn_ = std::move(other.key_fn_);
      key_cmp_fn_ = std::move(other.key_cmp_fn_);
      dummy_empty_state_ = other.dummy_empty_state_;
      reciprocal_ = other.reciprocal_;
      slot_count_ = other.slot_count_;
      used_ = other.used_;
      erased_ = other.erased_;
      resize_threshold_ = other.resize_threshold_;
      buffer_ = other.buffer_;
      states_ = ht_len() > 1 ? other.states_ : &dummy_empty_state_;
      other.resetToEmptySentinel();
    }
    return *this;
  }

  /// Copies @p other, preserving live base references. Aborts on allocation
  /// failure.
  FlatSmallHashtable& operator=(const FlatSmallHashtable& other) {
    if (this != &other) {
      using ReuseStorage = std::integral_constant<
          bool, impl::FlatSmallCanReuseCopyStorage<Entry>::value &&
                    std::is_nothrow_copy_assignable<HashFn>::value &&
                    std::is_nothrow_copy_assignable<KeyFn>::value &&
                    std::is_nothrow_copy_assignable<KeyCmpFn>::value>;
      if (copyIntoExistingStorage(other, ReuseStorage{})) return *this;

      Storage::destroy(buffer_, ht_len());
      resetToEmptySentinel();
      hash_fn_ = other.hash_fn_;
      key_fn_ = other.key_fn_;
      key_cmp_fn_ = other.key_cmp_fn_;
      Storage storage(other.ht_len());
      storage.copy(other);
      dummy_empty_state_ = other.dummy_empty_state_;
      reciprocal_ = other.reciprocal_;
      slot_count_ = other.slot_count_;
      used_ = other.used_;
      erased_ = other.erased_;
      resize_threshold_ = other.resize_threshold_;
      adopt(storage);
    }
    return *this;
  }

  /// @brief Rebuilds the table to remove tombstones and shrink capacity.
  /// Chooses the smallest capacity for the current size. Aborts on allocation
  /// failure.
  void compact() {
    int capacity_idx = initialCapacityIdx(size());
    if (kRadkePrimes[capacity_idx] == ht_len() && erased_ == 0) return;
    FlatSmallHashtable<Entry, Key, HashFn, KeyFn, KeyCmpFn> newt(
        size(), hash_fn_, key_fn_, key_cmp_fn_);
    for (auto& e : *this) {
      newt.insertRehashed(e);
    }
    *this = std::move(newt);
  }

  /// Inserts @p val unless its key exists. Returns the entry and whether it
  /// was inserted. Aborts on allocation failure or the 64000-entry limit.
  std::pair<Iterator, bool> insert(Entry val) {
    return this->template insertImpl<false>(val, [&]() {
      if (!rebuildForInsert()) std::abort();
      return insert(std::move(val));
    });
  }

  /// Tries to insert @p val. Returns {end(), false} without changing the table
  /// on storage exhaustion, or {existing, false} for a duplicate. Entry and
  /// policy operations are responsible for their own allocation failures.
  std::pair<Iterator, bool> try_insert(Entry val) {
    auto retry = [&]() -> std::pair<Iterator, bool> {
      if (!rebuildForInsert()) return {this->end(), false};
      return try_insert(std::move(val));
    };
    return this->template insertImpl<false>(val, retry);
  }

 protected:
  // Only a growable owner guarantees an empty bucket. Keep the extra
  // termination check out of the hot mutable map lookup on ESP32.
  template <typename K>
  Iterator lookup(const K& key) {
    return Base::template lookup<false>(key);
  }

 private:
  // Acquire all backing memory before transferring any live entries.
  // Keep the size-hint calculation at the call site for constant folding,
  // but share the allocation and setup code across constructors and growth.
#if defined(__GNUC__)
  [[gnu::noinline]]
#endif
  bool tryInitialize(int capacity_idx) {
    const impl::FlatSmallHashtableCapacity& capacity =
        impl::kMutableFlatSmallHashtableCapacities[capacity_idx];
    reciprocal_ = capacity.reciprocal;
    slot_count_ = capacity.slot_count;
    resize_threshold_ = capacity.mutableCapacity();
    Storage storage(ht_len());
    if (!storage.initialize()) return false;
    adopt(storage);
    return true;
  }

  // Reuses the allocation when both tables have the same bucket layout size.
  bool copyIntoExistingStorage(const FlatSmallHashtable& other,
                               std::true_type) {
    const uint16_t slots = ht_len();
    if (slots <= 1 || slots != other.ht_len()) return false;

    const Entry* source = other.buffer_;
    std::copy_n(source, slots, buffer_);
    std::copy_n(other.states_, slots, states_);
    hash_fn_ = other.hash_fn_;
    key_fn_ = other.key_fn_;
    key_cmp_fn_ = other.key_cmp_fn_;
    dummy_empty_state_ = other.dummy_empty_state_;
    used_ = other.used_;
    erased_ = other.erased_;
    return true;
  }

  bool copyIntoExistingStorage(const FlatSmallHashtable&, std::false_type) {
    return false;
  }

  /// Owns the entries and their trailing state bytes during construction.
  class Storage {
   public:
    explicit Storage(uint16_t slots)
        : slots_(slots), entries_(slots > 1 ? allocate(slots) : nullptr) {}

    ~Storage() {
      if (entries_ != nullptr) {
        destroyEntries(entries_, constructed_);
        deallocate(entries_);
      }
    }

    /// Starts both arrays and clears states. Returns false on allocation
    /// failure.
    bool initialize() {
      if (entries_ == nullptr) return slots_ == 1;
      constructEntries();
      auto states = ::new (static_cast<void*>(stateArray(entries_, slots_)))
          State[slots_];
      std::fill_n(states, slots_, State(EMPTY));
      return true;
    }

    /// Copies the existing bucket layout, including any tombstones.
    void copy(const FlatSmallHashtable& other) {
      if (slots_ == 1) return;
      if (entries_ == nullptr) std::abort();
      copyEntries(other, impl::FlatSmallDirectCopy<Entry>{});
      auto states = ::new (static_cast<void*>(stateArray(entries_, slots_)))
          State[slots_];
      std::copy_n(other.states_, slots_, states);
    }

    /// Transfers ownership to a fully initialized table.
    Entry* release() {
      Entry* entries = entries_;
      entries_ = nullptr;
      return entries;
    }

    /// Locates the control bytes after the aligned entry array.
    static State* stateArray(Entry* entries, uint16_t slots) {
      return reinterpret_cast<State*>(entries + slots);
    }

    /// Releases a table's fully initialized storage.
    static void destroy(Entry* entries, uint16_t slots) {
      if (entries == nullptr) return;
      destroyEntries(entries, slots);
      deallocate(entries);
    }

   private:
    // Use the nonthrowing allocation overload even with exceptions disabled.
    // Keep entries and trailing control bytes in one aligned allocation.
    static Entry* allocate(uint16_t slots) {
      // Preserve the original allocator's entry-sized rounding. Even a few
      // bytes change allocation classes and heap placement on ESP32.
      const size_t extra = 1 + (slots * sizeof(State) - 1) / sizeof(Entry);
      const size_t limit = SIZE_MAX / sizeof(Entry);
      if (slots > limit || extra > limit - slots) return nullptr;
      const size_t bytes = (slots + extra) * sizeof(Entry);
#if defined(__cpp_aligned_new)
      if (alignof(Entry) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
        return static_cast<Entry*>(::operator new(
            bytes, std::align_val_t(alignof(Entry)), std::nothrow));
      }
#endif
      return static_cast<Entry*>(::operator new(bytes, std::nothrow));
    }

    static void deallocate(Entry* entries) {
#if defined(__cpp_aligned_new)
      if (alignof(Entry) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
        ::operator delete(entries, std::align_val_t(alignof(Entry)));
        return;
      }
#endif
      ::operator delete(entries);
    }

    static void destroyEntries(Entry* entries, uint16_t slots) {
      for (uint16_t i = slots; i > 0; --i) entries[i - 1].~Entry();
    }

    void constructEntries() {
      ::new (static_cast<void*>(entries_)) Entry[slots_];
      constructed_ = slots_;
    }

    void copyEntries(const FlatSmallHashtable& other, std::true_type) {
      const Entry* source = other.buffer_;
      std::uninitialized_copy_n(source, slots_, entries_);
      constructed_ = slots_;
    }

    void copyEntries(const FlatSmallHashtable& other, std::false_type) {
      copyEntriesByBucket(other, std::is_copy_constructible<Entry>{});
    }

    // Start each entry's lifetime once. The count advances only after a
    // successful construction, so cleanup can destroy the completed prefix.
    void copyEntriesByBucket(const FlatSmallHashtable& other, std::true_type) {
      const Entry* source = other.buffer_;
      for (; constructed_ < slots_; ++constructed_) {
        void* destination = static_cast<void*>(entries_ + constructed_);
        if (other.states_[constructed_] < 0) {
          ::new (destination) Entry(source[constructed_]);
        } else {
          ::new (destination) Entry;
        }
      }
    }

    // Preserve copying for entries that support assignment only.
    void copyEntriesByBucket(const FlatSmallHashtable& other, std::false_type) {
      const Entry* source = other.buffer_;
      constructEntries();
      std::copy_n(source, slots_, entries_);
    }

    uint16_t slots_;
    Entry* entries_;
    uint16_t constructed_ = 0;
  };

  /// Transfers initialized storage and handles the empty-table sentinel.
  void adopt(Storage& storage) {
    buffer_ = storage.release();
    states_ = buffer_ == nullptr ? &dummy_empty_state_
                                 : Storage::stateArray(buffer_, ht_len());
  }

  /// Places a known-unique entry into a fresh table with room for it.
  void insertRehashed(Entry& entry) {
    const uint32_t hash = hash_fn_(key_fn_(entry));
    internal::FlatSmallHashtableProbe probe(reduceHash(hash), ht_len());
    while (states_[probe.position()] != EMPTY) probe.advance();
    placeAt(probe.position(), entry,
            static_cast<State>(impl::FlatSmallOccupiedState<HashFn>(hash)));
  }

  /// Grows for live entries or reclaims tombstones without shrinking storage.
  bool rebuildForInsert() {
    if (size() == 64000) return false;
    uint32_t size_hint = capacity();
    if (size() >= capacity()) {
      size_hint =
          std::min<uint32_t>(64000, std::max<uint32_t>(1, 2u * capacity()));
    }
    FlatSmallHashtable newt(0, hash_fn_, key_fn_, key_cmp_fn_);
    if (!newt.tryInitialize(initialCapacityIdx(size_hint))) return false;
    assert(newt.capacity() >= size() + 1);
    for (auto& entry : *this) newt.insertRehashed(entry);
    if (newt.capacity() == capacity()) {
      // Keep the original arrays to avoid allocator churn when only cleaning.
      used_ = newt.used_;
      erased_ = 0;
      dummy_empty_state_ = newt.dummy_empty_state_;
      memcpy(states_, newt.states_, ht_len() * sizeof(State));
      for (size_t i = 0; i < ht_len(); ++i) {
        buffer_[i] = std::move(newt.buffer_[i]);
      }
    } else {
      *this = std::move(newt);
    }
    return true;
  }

  void resetToEmptySentinel() {
    reciprocal_ = impl::kMutableFlatSmallHashtableCapacities[0].reciprocal;
    slot_count_ = 1;
    used_ = 0;
    erased_ = 0;
    resize_threshold_ = 0;
    buffer_ = nullptr;
    dummy_empty_state_ = EMPTY;
    states_ = &dummy_empty_state_;
  }
};

}  // namespace roo_collections
