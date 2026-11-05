#include <algorithm>
#include <map>
#include <numeric>
#include <queue>
#include <random>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "buffer/buffer_pool_manager.h"
#include "catalog/schema.h"
#include "gtest/gtest.h"
#include "storage/b_plus_tree_utils.h"
#include "storage/disk/disk_manager_memory.h"
#include "storage/index/b_plus_tree.h"

namespace bustub {

using DeleteKey = GenericKey<8>;
using DeleteComparator = GenericComparator<8>;

template <ssize_t Tombs>
using DeleteTree = BPlusTree<DeleteKey, RID, DeleteComparator, Tombs>;

auto MakeDeleteKey(int value) -> DeleteKey {
  DeleteKey key;
  key.SetFromInteger(value);
  return key;
}

template <ssize_t Tombs>
void CheckDeletedTree(DeleteTree<Tombs> &tree, BufferPoolManager &bpm, const DeleteComparator &comparator,
                      const std::map<int, RID> &expected) {
  using Leaf = BPlusTreeLeafPage<DeleteKey, RID, DeleteComparator, Tombs>;
  using Internal = BPlusTreeInternalPage<DeleteKey, page_id_t, DeleteComparator>;
  const auto root = tree.GetRootPageId();
  if (root == INVALID_PAGE_ID) {
    ASSERT_TRUE(expected.empty());
    return;
  }
  ASSERT_TRUE((IsTreeValid<DeleteKey, RID, DeleteComparator, Tombs>(root, &bpm, comparator)));
  std::queue<std::pair<page_id_t, int>> pending;
  std::unordered_set<page_id_t> visited;
  std::vector<page_id_t> leaf_ids;
  std::vector<page_id_t> next_ids;
  std::map<int, RID> actual;
  pending.emplace(root, 0);
  int leaf_depth = -1;
  while (!pending.empty()) {
    const auto [id, depth] = pending.front();
    pending.pop();
    ASSERT_TRUE(visited.insert(id).second);
    auto guard = bpm.ReadPage(id);
    const auto *page = guard.As<BPlusTreePage>();
    ASSERT_GT(page->GetSize(), 0);
    ASSERT_LE(page->GetSize(), page->GetMaxSize());
    if (id != root) {
      ASSERT_GE(page->GetSize(), page->GetMinSize());
    }
    if (!page->IsLeafPage()) {
      const auto *internal = guard.As<Internal>();
      ASSERT_GE(internal->GetSize(), 2);
      for (int i = 0; i < internal->GetSize(); i++) {
        pending.emplace(internal->ValueAt(i), depth + 1);
      }
      continue;
    }
    const auto *leaf = guard.As<Leaf>();
    if (leaf_depth == -1) {
      leaf_depth = depth;
    }
    ASSERT_EQ(depth, leaf_depth);
    leaf_ids.push_back(id);
    next_ids.push_back(leaf->GetNextPageId());
    const auto tombs = leaf->GetTombstones();
    ASSERT_LE(tombs.size(), static_cast<size_t>(Tombs < 0 ? LEAF_PAGE_DEFAULT_TOMB_CNT : Tombs));
    size_t deleted = 0;
    for (int i = 0; i < leaf->GetSize(); i++) {
      const auto key = leaf->KeyAt(i);
      if (leaf->IsTombstone(i)) {
        deleted++;
        ASSERT_EQ(std::count_if(tombs.begin(), tombs.end(), [&](const auto &t) { return comparator(t, key) == 0; }), 1);
      } else {
        ASSERT_TRUE(actual.emplace(key.ToString(), leaf->ValueAt(i)).second);
      }
    }
    ASSERT_EQ(deleted, tombs.size());
  }
  ASSERT_EQ(actual, expected);
  for (size_t i = 0; i < leaf_ids.size(); i++) {
    ASSERT_EQ(next_ids[i], i + 1 < leaf_ids.size() ? leaf_ids[i + 1] : INVALID_PAGE_ID);
  }
  for (auto id : visited) {
    const auto pins = bpm.GetPinCount(id);
    ASSERT_TRUE(!pins.has_value() || pins.value() == 0);
  }
}

template <typename TombCount>
class BPlusTreeRemoveTest : public ::testing::Test {};

using TombCounts = ::testing::Types<std::integral_constant<ssize_t, 0>, std::integral_constant<ssize_t, 1>,
                                    std::integral_constant<ssize_t, 2>, std::integral_constant<ssize_t, 3>,
                                    std::integral_constant<ssize_t, -1>>;
TYPED_TEST_SUITE(BPlusTreeRemoveTest, TombCounts);

TYPED_TEST(BPlusTreeRemoveTest, DrainAndReinsert) {
  Schema schema({Column("a", TypeId::BIGINT)});
  DeleteComparator comparator(&schema);
  std::mt19937 random(445);
  for (int leaf_size : {2, 3, 4, 6}) {
    for (int internal_size : {3, 5}) {
      for (int order = 0; order < 3; order++) {
        SCOPED_TRACE(::testing::Message() << leaf_size << "," << internal_size << "," << order);
        DiskManagerUnlimitedMemory disk;
        BufferPoolManager bpm(20, &disk);
        DeleteTree<TypeParam::value> tree("index", bpm.NewPage(), &bpm, comparator, leaf_size, internal_size);
        std::vector<int> keys(128);
        std::iota(keys.begin(), keys.end(), -64);
        std::shuffle(keys.begin(), keys.end(), random);
        std::map<int, RID> expected;
        for (int key : keys) {
          RID value(key + 64, key + 128);
          ASSERT_TRUE(tree.Insert(MakeDeleteKey(key), value));
          expected.emplace(key, value);
        }
        if (order != 2) {
          std::sort(keys.begin(), keys.end());
          if (order == 1) {
            std::reverse(keys.begin(), keys.end());
          }
        }
        for (size_t i = 0; i < keys.size(); i++) {
          const auto key = MakeDeleteKey(keys[i]);
          tree.Remove(key);
          tree.Remove(key);
          expected.erase(keys[i]);
          std::vector<RID> result;
          ASSERT_FALSE(tree.GetValue(key, &result));
          ASSERT_TRUE(result.empty());
          if (i % 16 == 0 || i + 1 == keys.size()) {
            CheckDeletedTree(tree, bpm, comparator, expected);
          }
        }
        if constexpr (TypeParam::value <= 0) {
          ASSERT_TRUE(tree.IsEmpty());
          ASSERT_EQ(tree.GetRootPageId(), INVALID_PAGE_ID);
        }
        for (int key : keys) {
          RID value(key + 100, key + 200);
          ASSERT_TRUE(tree.Insert(MakeDeleteKey(key), value));
          ASSERT_FALSE(tree.Insert(MakeDeleteKey(key), RID(999, 999)));
          expected.emplace(key, value);
          std::vector<RID> result;
          ASSERT_TRUE(tree.GetValue(MakeDeleteKey(key), &result));
          ASSERT_EQ(result, std::vector<RID>({value}));
        }
        CheckDeletedTree(tree, bpm, comparator, expected);
      }
    }
  }
}

TYPED_TEST(BPlusTreeRemoveTest, MixedOperationsMatchMap) {
  Schema schema({Column("a", TypeId::BIGINT)});
  DeleteComparator comparator(&schema);
  for (int leaf_size : {3, 4, 5, 8}) {
    DiskManagerUnlimitedMemory disk;
    BufferPoolManager bpm(16, &disk);
    DeleteTree<TypeParam::value> tree("index", bpm.NewPage(), &bpm, comparator, leaf_size, 4);
    std::map<int, RID> expected;
    std::mt19937 random(2026);
    for (int step = 0; step < 1500; step++) {
      const int key = static_cast<int>(random() % 128) - 64;
      if (random() % 2 == 0) {
        const RID value(step, key + 64);
        const bool inserted = expected.emplace(key, value).second;
        ASSERT_EQ(tree.Insert(MakeDeleteKey(key), value), inserted);
      } else {
        tree.Remove(MakeDeleteKey(key));
        expected.erase(key);
      }
      if (step % 100 == 0 || step == 1499) {
        for (int probe = -65; probe <= 65; probe++) {
          std::vector<RID> result;
          const auto found = expected.find(probe);
          ASSERT_EQ(tree.GetValue(MakeDeleteKey(probe), &result), found != expected.end());
          if (found != expected.end()) {
            ASSERT_EQ(result, std::vector<RID>({found->second}));
          } else {
            ASSERT_TRUE(result.empty());
          }
        }
        CheckDeletedTree(tree, bpm, comparator, expected);
      }
    }
  }
}

TEST(BPlusTreeTombstoneOrderTest, FlushShiftAndRevive) {
  using Leaf = BPlusTreeLeafPage<DeleteKey, RID, DeleteComparator, 2>;
  Schema schema({Column("a", TypeId::BIGINT)});
  DeleteComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(4, &disk);
  DeleteTree<2> tree("index", bpm.NewPage(), &bpm, comparator, 8, 4);
  for (int key : {10, 20, 30, 40, 50}) {
    ASSERT_TRUE(tree.Insert(MakeDeleteKey(key), RID(0, key)));
  }
  tree.Remove(MakeDeleteKey(40));
  tree.Remove(MakeDeleteKey(20));
  ASSERT_TRUE(tree.Insert(MakeDeleteKey(5), RID(0, 5)));
  tree.Remove(MakeDeleteKey(30));
  tree.Remove(MakeDeleteKey(20));
  {
    auto guard = bpm.ReadPage(tree.GetRootPageId());
    const auto *leaf = guard.As<Leaf>();
    const auto tombs = leaf->GetTombstones();
    ASSERT_EQ(leaf->GetSize(), 5);
    ASSERT_EQ(tombs.size(), 2);
    ASSERT_EQ(tombs[0].ToString(), 20);
    ASSERT_EQ(tombs[1].ToString(), 30);
    ASSERT_EQ(leaf->KeyAt(2).ToString(), 20);
    ASSERT_EQ(leaf->KeyAt(3).ToString(), 30);
  }
  ASSERT_TRUE(tree.Insert(MakeDeleteKey(20), RID(1, 200)));
  tree.Remove(MakeDeleteKey(50));
  tree.Remove(MakeDeleteKey(5));
  {
    auto guard = bpm.ReadPage(tree.GetRootPageId());
    const auto tombs = guard.As<Leaf>()->GetTombstones();
    ASSERT_EQ(tombs.size(), 2);
    ASSERT_EQ(tombs[0].ToString(), 50);
    ASSERT_EQ(tombs[1].ToString(), 5);
  }
  const std::map<int, RID> expected{{10, RID(0, 10)}, {20, RID(1, 200)}};
  CheckDeletedTree(tree, bpm, comparator, expected);
}

TEST(BPlusTreeTombstoneOrderTest, MultipleBorrowedTombstonesKeepOrder) {
  using Leaf = BPlusTreeLeafPage<DeleteKey, RID, DeleteComparator, 2>;
  Schema schema({Column("a", TypeId::BIGINT)});
  DeleteComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(8, &disk);
  DeleteTree<2> tree("index", bpm.NewPage(), &bpm, comparator, 6, 4);
  for (int key : {0, 10, 20, 30, 40, 50, 5, 15}) {
    ASSERT_TRUE(tree.Insert(MakeDeleteKey(key), RID(0, key)));
  }
  for (int key : {15, 20, 30, 40, 50}) {
    tree.Remove(MakeDeleteKey(key));
  }
  {
    auto guard = bpm.ReadPage(tree.GetRootPageId());
    ASSERT_TRUE(guard.As<BPlusTreePage>()->IsLeafPage());
    const auto tombs = guard.As<Leaf>()->GetTombstones();
    ASSERT_EQ(tombs.size(), 2);
    ASSERT_EQ(tombs[0].ToString(), 15);
    ASSERT_EQ(tombs[1].ToString(), 20);
  }
  const std::map<int, RID> expected{{0, RID(0, 0)}, {5, RID(0, 5)}, {10, RID(0, 10)}};
  CheckDeletedTree(tree, bpm, comparator, expected);
}

}
