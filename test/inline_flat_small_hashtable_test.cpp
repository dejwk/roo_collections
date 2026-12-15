#include <iterator>
#include <memory>

#include "gtest/gtest.h"
#include "roo_collections/flat_small_hash_map.h"
#include "roo_collections/flat_small_hash_set.h"
#include "roo_collections/immutable_flat_small_hash_map.h"
#include "roo_collections/inline_flat_small_hash_map.h"
#include "roo_collections/inline_flat_small_hash_set.h"

namespace roo_collections {
namespace {

struct Collide {
  using is_transparent = void;
  size_t operator()(int) const { return 73; }
};

struct Equal {
  using is_transparent = void;
  unsigned* calls;

  bool operator()(int a, int b) const {
    ++*calls;
    return a == b;
  }
};

// Verifies every physical slot can hold a colliding key. Misses terminate
// after one pass even through the shared read-only interface and tombstones.
TEST(InlineFlatSmallHashtable, CompleteProbeAndReuse) {
  unsigned calls = 0;
  using Map = InlineFlatSmallHashMap<int, int, 16, Collide, Equal>;
  Map map(Collide{}, Equal{&calls});
  const Map::read_only_type& view = map;
  ASSERT_EQ(map.capacity(), 19);
  ASSERT_EQ(map.ht_len(), 19);
  for (int i = 0; i < 19; ++i) ASSERT_TRUE(map.try_insert({i, i}).second);
  calls = 0;
  EXPECT_FALSE(view.contains(-1L));
  EXPECT_EQ(calls, 19u);
  EXPECT_EQ(map.find(-1), map.end());
  EXPECT_FALSE(map.erase(-1L));
  auto failed = map.try_insert({19, 42});
  EXPECT_EQ(failed.first, map.end());
  EXPECT_FALSE(failed.second);
  EXPECT_FALSE(map.try_insert_or_assign(19, 0));
  EXPECT_EQ(map.try_emplace(19), nullptr);
  ASSERT_TRUE(map.try_insert_or_assign(18, 123));
  EXPECT_EQ(*map.try_emplace(18), 123);
  map[18L] = 18;
  for (int i = 0; i < 1000; ++i) {
    ASSERT_TRUE(map.erase(i));
    ASSERT_FALSE(map.contains(i));
    auto duplicate = map.insert({i + 18, 9999});
    ASSERT_FALSE(duplicate.second);
    ASSERT_EQ(duplicate.first->second, i + 18);
    ASSERT_TRUE(map.try_insert({i + 19, i + 19}).second);
    ASSERT_EQ(view.size(), 19);
  }
  EXPECT_EQ(std::distance(view.begin(), view.end()), 19);
  auto it = map.begin();
  while (it != map.end()) it = map.erase(it);
  EXPECT_TRUE(view.empty());
  EXPECT_TRUE(map.try_insert({1, 1}).second);
  map.clear();
  EXPECT_TRUE(view.empty());
  EXPECT_EQ(map.capacity(), 19);
}

// Verifies the empty sentinel, smallest prime and final 16-bit bucket count.
TEST(InlineFlatSmallHashtable, CapacityBoundaries) {
  InlineFlatSmallHashSet<int, 0> zero;
  EXPECT_EQ(zero.capacity(), 0);
  EXPECT_EQ(zero.try_insert(1).first, zero.end());
  EXPECT_FALSE(zero.erase(1));
  InlineFlatSmallHashSet<int, 1> tiny = {1, 2, 3, 1};
  EXPECT_EQ(tiny.size(), 3);
  EXPECT_FALSE(tiny.erase(4));
  EXPECT_FALSE(tiny.contains(4));
  InlineFlatSmallHashSet<int, 65519> large;
  for (int i = 0; i < 65519; ++i) ASSERT_TRUE(large.try_insert(i).second);
  EXPECT_FALSE(large.contains(65519));
  EXPECT_EQ(large.try_insert(65519).first, large.end());
  ASSERT_TRUE(large.erase(65518));
  EXPECT_TRUE(large.try_insert(65519).second);
  EXPECT_EQ(large.size(), 65519);
}

// Verifies references stay attached to each owner across copies, moves,
// assignment and source reuse, including a tombstone in the occupied bitmap.
TEST(InlineFlatSmallHashtable, LiveBases) {
  using Map = InlineFlatSmallHashMap<int, int, 3>;
  Map source = {{1, 10}, {2, 20}, {3, 30}};
  const Map::read_only_type& src = source;
  ASSERT_TRUE(source.erase(3));
  Map copy(source);
  Map assigned;
  const Map::read_only_type& dst = assigned;
  assigned = source;
  Map moved(std::move(source));
  EXPECT_TRUE(src.empty());
  EXPECT_EQ(dst.at(2), 20);
  EXPECT_EQ(copy, moved);
  source[5] = 50;
  EXPECT_EQ(src.at(5), 50);
  assigned = std::move(moved);
  EXPECT_TRUE(moved.empty());
  EXPECT_EQ(dst.at(1), 10);
  copy[2] = 77;
  EXPECT_EQ(dst.at(2), 20);
  FlatSmallHashMap<int, int> heap{{1, 10}, {2, 20}};
  constexpr static ImmutableFlatSmallHashMap fixed(
      WithMapping<int, int>({{1, 10}, {2, 20}}));
  EXPECT_EQ(heap, assigned);
  EXPECT_EQ(assigned, fixed);
  EXPECT_EQ(fixed, assigned);

  using Mutable =
      MutableFlatSmallHashtable<std::pair<int, int>, int, DefaultHashFn<int>,
                                MapKeyFn<int, int>>;
  Mutable* owners[] = {&assigned, &heap};
  for (Mutable* owner : owners) {
    ASSERT_TRUE(owner->erase(1));
    ASSERT_EQ(owner->size(), 1);
    owner->begin()->second = 42;
    EXPECT_EQ(owner->find(2)->second, 42);
    owner->clear();
    EXPECT_TRUE(owner->empty());
  }
  EXPECT_TRUE(dst.empty());
}

// Verifies the raw record table uses its key extractor for single-pass
// range construction and preserves the first value of duplicate entries.
TEST(InlineFlatSmallHashtable, Records) {
  struct Record {
    int key;
    int data;
  };
  struct Extract {
    const int& operator()(const Record& r) const { return r.key; }
  };
  const Record entries[] = {{1, 10}, {2, 20}, {1, 99}};
  InlineFlatSmallHashtable<Record, int, 2, DefaultHashFn<int>, Extract> table(
      std::begin(entries), std::end(entries));
  EXPECT_EQ(table.size(), 2);
  EXPECT_EQ(table.find(1)->data, 10);
}

// Verifies full-table duplicate detection, moves and reinsertion with
// noncopyable values. The stored objects own their own memory.
TEST(InlineFlatSmallHashtable, MoveOnly) {
  using Map = InlineFlatSmallHashMap<int, std::unique_ptr<int>, 3>;
  Map source;
  for (int i = 0; i < 3; ++i) source[i].reset(new int(i));
  Map moved(std::move(source));
  EXPECT_TRUE(source.empty());
  ASSERT_TRUE(moved.erase(1));
  EXPECT_NE(moved.try_emplace(4), nullptr);
  EXPECT_EQ(*moved.at(2), 2);
  source = std::move(moved);
  EXPECT_TRUE(moved.empty());
  EXPECT_EQ(*source.at(2), 2);
}

// Verifies unchecked overflow fails even in release builds.
TEST(InlineFlatSmallHashtable, UncheckedFailure) {
  InlineFlatSmallHashMap<int, int, 3> map{{1, 1}, {2, 2}, {3, 3}};
  EXPECT_DEATH_IF_SUPPORTED(map[4] = 4, "");
  EXPECT_DEATH_IF_SUPPORTED(map.insert({4, 4}), "");
  using Set = InlineFlatSmallHashSet<int, 3>;
  EXPECT_DEATH_IF_SUPPORTED((Set{0, 1, 2, 3}), "");
}

}  // namespace
}  // namespace roo_collections
