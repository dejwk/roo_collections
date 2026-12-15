#include <cstdlib>
#include <new>

#include "roo_collections/flat_small_hash_map.h"

namespace {
bool fail_allocation = false;
unsigned allocations = 0;

struct IdentityHash {
  size_t operator()(int key) const { return key; }
};
}  // namespace

// Observe all scalar and array allocations in a standalone test binary.
void* operator new(size_t bytes) {
  ++allocations;
  void* ptr = std::malloc(bytes);
  if (ptr == nullptr) std::abort();
  return ptr;
}

void* operator new[](size_t bytes) { return ::operator new(bytes); }

void* operator new(size_t bytes, const std::nothrow_t&) noexcept {
  if (fail_allocation) {
    ++allocations;
    return nullptr;
  }
  return ::operator new(bytes);
}

void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, size_t) noexcept { std::free(ptr); }

// Verifies failed growth leaves the original contents and storage
// untouched.
int main() {
  using namespace roo_collections;
  FlatSmallHashMap<int, int> map(1);
  map[1] = 10;
  map[2] = 20;
  const int* saved = &map.at(1);
  FlatSmallHashMap<int, int> sentinel(0);
  // Fill ten of eleven buckets, four of which have become tombstones.
  // The next empty bucket requires a same-capacity cleanup.
  FlatSmallHashMap<int, int, IdentityHash> churn(8);
  for (int i = 0; i < 8; ++i) churn[i] = i;
  for (int i = 0; i < 4; ++i) churn.erase(i);
  churn[8] = 8;
  churn[9] = 9;
  const int* retained = &churn.at(6);

  fail_allocation = true;
  if (map.try_emplace(3) != nullptr || map.try_insert_or_assign(3, 30)) {
    return 1;
  }
  if (map.size() != 2 || &map.at(1) != saved || map.at(2) != 20) return 2;
  if (!map.try_insert_or_assign(1, 11) || *saved != 11) return 3;
  if (sentinel.try_emplace(0) != nullptr || !sentinel.empty()) return 4;
  if (churn.try_insert_or_assign(10, 10) || churn.size() != 6) return 5;
  if (&churn.at(6) != retained || *retained != 6) return 6;
  if (!churn.try_insert({1, 1}).second) return 7;

  fail_allocation = false;
  if (!map.try_insert({3, 30}).second || map.at(3) != 30) return 8;
  return 0;
}
