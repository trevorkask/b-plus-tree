#include <algorithm>
#include <numeric>
#include <queue>
#include <random>
#include <tuple>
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

using TestKey = GenericKey<8>;
using TestComparator = GenericComparator<8>;
using TestTree = BPlusTree<TestKey, RID, TestComparator>;
using TestLeaf = BPlusTreeLeafPage<TestKey, RID, TestComparator>;
using TestInternal = BPlusTreeInternalPage<TestKey, page_id_t, TestComparator>;

TEST(BPlusTreeSearchInsertTest, EmptyAndDuplicateKeys) {
  Schema schema({Column("a", TypeId::BIGINT)});
  TestComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(4, &disk);
  TestTree tree("index", bpm.NewPage(), &bpm, comparator, 3, 3);
  TestKey key;
  key.SetFromInteger(42);
  std::vector<RID> result{RID(9, 9)};
  ASSERT_TRUE(tree.IsEmpty());
  ASSERT_EQ(tree.GetRootPageId(), INVALID_PAGE_ID);
  ASSERT_FALSE(tree.GetValue(key, &result));
  ASSERT_EQ(result, std::vector<RID>({RID(9, 9)}));
  ASSERT_TRUE(tree.Insert(key, RID(1, 42)));
  ASSERT_FALSE(tree.IsEmpty());
  const auto root = tree.GetRootPageId();
  ASSERT_FALSE(tree.Insert(key, RID(2, 99)));
  ASSERT_EQ(tree.GetRootPageId(), root);
  ASSERT_TRUE(tree.GetValue(key, &result));
  ASSERT_EQ(result, std::vector<RID>({RID(9, 9), RID(1, 42)}));
}

class BPlusTreeSplitTest : public ::testing::TestWithParam<std::tuple<int, int, int>> {};

TEST_P(BPlusTreeSplitTest, SearchAndLeafLinksAfterSplits) {
  const auto [leaf_size, internal_size, order] = GetParam();
  Schema schema({Column("a", TypeId::BIGINT)});
  TestComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(20, &disk);
  const auto header_id = bpm.NewPage();
  TestTree tree("index", header_id, &bpm, comparator, leaf_size, internal_size);
  std::vector<int> keys(600);
  std::iota(keys.begin(), keys.end(), -300);
  if (order == 1) {
    std::reverse(keys.begin(), keys.end());
  } else if (order == 2) {
    std::mt19937 random(445);
    std::shuffle(keys.begin(), keys.end(), random);
  }
  for (int value : keys) {
    TestKey key;
    key.SetFromInteger(value * 2);
    ASSERT_TRUE(tree.Insert(key, RID(value + 300, value + 600)));
    std::vector<RID> result;
    ASSERT_TRUE(tree.GetValue(key, &result));
    ASSERT_EQ(result, std::vector<RID>({RID(value + 300, value + 600)}));
  }
  const auto root_id = tree.GetRootPageId();
  ASSERT_NE(root_id, INVALID_PAGE_ID);
  {
    auto header = bpm.ReadPage(header_id);
    ASSERT_EQ(header.As<BPlusTreeHeaderPage>()->root_page_id_, root_id);
  }
  ASSERT_TRUE((IsTreeValid<TestKey, RID, TestComparator>(root_id, &bpm, comparator)));
  for (int value : keys) {
    TestKey key;
    key.SetFromInteger(value * 2);
    ASSERT_FALSE(tree.Insert(key, RID(999, 999)));
    std::vector<RID> result;
    ASSERT_TRUE(tree.GetValue(key, &result));
    ASSERT_EQ(result, std::vector<RID>({RID(value + 300, value + 600)}));
    key.SetFromInteger(value * 2 + 1);
    result.clear();
    ASSERT_FALSE(tree.GetValue(key, &result));
    ASSERT_TRUE(result.empty());
  }
  ASSERT_EQ(tree.GetRootPageId(), root_id);

  std::queue<std::pair<page_id_t, int>> pending;
  pending.emplace(root_id, 0);
  std::unordered_set<page_id_t> visited;
  std::vector<page_id_t> leaves;
  int leaf_depth = -1;
  while (!pending.empty()) {
    const auto [page_id, depth] = pending.front();
    pending.pop();
    ASSERT_TRUE(visited.insert(page_id).second);
    auto guard = bpm.ReadPage(page_id);
    const auto *page = guard.As<BPlusTreePage>();
    ASSERT_LE(page->GetSize(), page->GetMaxSize());
    if (page_id != root_id) {
      ASSERT_GE(page->GetSize(), page->GetMinSize());
    }
    if (page->IsLeafPage()) {
      ASSERT_LT(page->GetSize(), leaf_size);
      if (leaf_depth == -1) {
        leaf_depth = depth;
      }
      ASSERT_EQ(depth, leaf_depth);
      leaves.push_back(page_id);
    } else {
      const auto *internal = guard.As<TestInternal>();
      ASSERT_GE(internal->GetSize(), 2);
      for (int i = 0; i < internal->GetSize(); i++) {
        pending.emplace(internal->ValueAt(i), depth + 1);
      }
    }
  }
  ASSERT_GT(leaf_depth, 1);
  ASSERT_GT(visited.size(), 20);
  int expected = -300;
  for (size_t i = 0; i < leaves.size(); i++) {
    auto guard = bpm.ReadPage(leaves[i]);
    const auto *leaf = guard.As<TestLeaf>();
    ASSERT_EQ(leaf->GetNextPageId(), i + 1 < leaves.size() ? leaves[i + 1] : INVALID_PAGE_ID);
    for (int j = 0; j < leaf->GetSize(); j++) {
      ASSERT_EQ(leaf->KeyAt(j).ToString(), expected * 2);
      ASSERT_EQ(leaf->ValueAt(j), RID(expected + 300, expected + 600));
      expected++;
    }
  }
  ASSERT_EQ(expected, 300);
  const auto header_pins = bpm.GetPinCount(header_id);
  ASSERT_TRUE(!header_pins.has_value() || header_pins.value() == 0);
  for (auto page_id : visited) {
    const auto pins = bpm.GetPinCount(page_id);
    ASSERT_TRUE(!pins.has_value() || pins.value() == 0);
  }
}

INSTANTIATE_TEST_SUITE_P(PageSizes, BPlusTreeSplitTest,
                         ::testing::Combine(::testing::Values(2, 3, 4, 5, 8), ::testing::Values(3, 4, 5, 8),
                                            ::testing::Values(0, 1, 2)));

TEST(BPlusTreeSearchInsertTest, FullPageInternalSplit) {
  using Key = GenericKey<64>;
  using Comparator = GenericComparator<64>;
  Schema schema({Column("a", TypeId::BIGINT)});
  Comparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(16, &disk);
  const int leaf_capacity = (BUSTUB_PAGE_SIZE - LEAF_PAGE_HEADER_SIZE - sizeof(size_t)) / (sizeof(Key) + sizeof(RID));
  const int internal_capacity = (BUSTUB_PAGE_SIZE - INTERNAL_PAGE_HEADER_SIZE) / (sizeof(Key) + sizeof(page_id_t));
  BPlusTree<Key, RID, Comparator> tree("index", bpm.NewPage(), &bpm, comparator, leaf_capacity, internal_capacity);
  std::vector<int> keys(leaf_capacity * internal_capacity + 1);
  std::iota(keys.begin(), keys.end(), 0);
  std::mt19937 random(2026);
  std::shuffle(keys.begin(), keys.end(), random);
  for (int value : keys) {
    Key key;
    key.SetFromInteger(value);
    ASSERT_TRUE(tree.Insert(key, RID(value, value + 1)));
  }
  ASSERT_TRUE((IsTreeValid<Key, RID, Comparator>(tree.GetRootPageId(), &bpm, comparator)));
  {
    auto root = bpm.ReadPage(tree.GetRootPageId());
    ASSERT_FALSE(root.As<BPlusTreePage>()->IsLeafPage());
    const auto child_id = root.As<BPlusTreeInternalPage<Key, page_id_t, Comparator>>()->ValueAt(0);
    auto child = bpm.ReadPage(child_id);
    ASSERT_FALSE(child.As<BPlusTreePage>()->IsLeafPage());
  }
  for (int value : keys) {
    Key key;
    key.SetFromInteger(value);
    std::vector<RID> result;
    ASSERT_TRUE(tree.GetValue(key, &result));
    ASSERT_EQ(result, std::vector<RID>({RID(value, value + 1)}));
  }
}

}
