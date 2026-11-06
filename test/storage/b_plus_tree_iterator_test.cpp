#include <algorithm>
#include <map>
#include <numeric>
#include <queue>
#include <random>
#include <type_traits>
#include <utility>
#include <vector>

#include "buffer/buffer_pool_manager.h"
#include "catalog/schema.h"
#include "gtest/gtest.h"
#include "storage/disk/disk_manager_memory.h"
#include "storage/index/b_plus_tree.h"

namespace bustub {

using ScanKey = GenericKey<8>;
using ScanComparator = GenericComparator<8>;
using ScanIterator = IndexIterator<ScanKey, RID, ScanComparator>;

auto MakeScanKey(int value) -> ScanKey {
  ScanKey key;
  key.SetFromInteger(value);
  return key;
}

template <ssize_t Tombs>
void CheckScan(BPlusTree<ScanKey, RID, ScanComparator, Tombs> &tree, const std::map<int, RID> &expected) {
  auto entry = expected.begin();
  for (auto iter = tree.Begin(); iter != tree.End(); ++iter) {
    ASSERT_NE(entry, expected.end());
    const auto [key, value] = *iter;
    ASSERT_EQ(key.ToString(), entry->first);
    ASSERT_EQ(value, entry->second);
    ++entry;
  }
  ASSERT_EQ(entry, expected.end());
  for (int probe : {-1000, -201, -200, -199, -3, 0, 1, 76, 197, 198, 199, 1000}) {
    auto iter = tree.Begin(MakeScanKey(probe));
    for (auto it = expected.lower_bound(probe); it != expected.end(); ++it) {
      ASSERT_FALSE(iter.IsEnd());
      ASSERT_EQ((*iter).first.ToString(), it->first);
      ASSERT_EQ((*iter).second, it->second);
      ASSERT_EQ(&(++iter), &iter);
    }
    ASSERT_TRUE(iter.IsEnd());
    ASSERT_TRUE(iter == tree.End());
  }
}

TEST(BPlusTreeIteratorTest, EmptyAndEndIterators) {
  Schema schema({Column("a", TypeId::BIGINT)});
  ScanComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(4, &disk);
  BPlusTree<ScanKey, RID, ScanComparator> tree("index", bpm.NewPage(), &bpm, comparator, 4, 3);
  ScanIterator iter;
  ASSERT_TRUE(iter.IsEnd());
  ASSERT_TRUE(iter == tree.End());
  ASSERT_FALSE(iter != tree.End());
  ASSERT_TRUE(tree.Begin().IsEnd());
  ASSERT_TRUE(tree.Begin(MakeScanKey(0)).IsEnd());
  ASSERT_EQ(&(++iter), &iter);
  ASSERT_TRUE(iter.IsEnd());
  const auto reads = tree.bpm_->GetReads();
  ASSERT_TRUE(tree.End().IsEnd());
  ASSERT_EQ(tree.bpm_->GetReads(), reads);
}

TEST(BPlusTreeIteratorTest, ReferencesAndMoveOwnership) {
  using Leaf = BPlusTreeLeafPage<ScanKey, RID, ScanComparator>;
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(4, &disk);
  auto traced = std::make_shared<TracedBufferPoolManager>(&bpm);
  const auto left_id = bpm.NewPage();
  const auto right_id = bpm.NewPage();
  {
    auto guard = bpm.WritePage(left_id);
    auto *leaf = guard.AsMut<Leaf>();
    leaf->Init(4);
    leaf->InsertAt(0, MakeScanKey(1), RID(0, 1));
    leaf->InsertAt(1, MakeScanKey(3), RID(0, 3));
    leaf->SetNextPageId(right_id);
  }
  {
    auto guard = bpm.WritePage(right_id);
    auto *leaf = guard.AsMut<Leaf>();
    leaf->Init(4);
    leaf->InsertAt(0, MakeScanKey(5), RID(0, 5));
  }
  {
    auto guard = bpm.ReadPage(left_id);
    const auto expected = guard.As<Leaf>()->EntryAt(0);
    ScanIterator first(traced, std::move(guard), 0);
    ASSERT_EQ(&(*first).first, &expected.first);
    ASSERT_EQ(&(*first).second, &expected.second);
    const auto saved = *first;
    ++first;
    ASSERT_EQ(saved.first.ToString(), 1);
    ASSERT_EQ(saved.second, RID(0, 1));
    ASSERT_EQ((*first).first.ToString(), 3);
    ASSERT_TRUE(first == first);
    ASSERT_EQ(bpm.GetPinCount(left_id), 1);
    ScanIterator moved(std::move(first));
    ASSERT_TRUE(first.IsEnd());
    ASSERT_EQ((*moved).first.ToString(), 3);
    ASSERT_EQ(bpm.GetPinCount(left_id), 1);
    ScanIterator target(traced, bpm.ReadPage(right_id), 0);
    ASSERT_TRUE(target != moved);
    target = std::move(moved);
    ASSERT_TRUE(moved.IsEnd());
    ASSERT_EQ(bpm.GetPinCount(right_id), 0);
    ASSERT_EQ(bpm.GetPinCount(left_id), 1);
    auto &same = target;
    target = std::move(same);
    ASSERT_EQ((*target).first.ToString(), 3);
    ++target;
    ASSERT_EQ((*target).first.ToString(), 5);
    ASSERT_EQ(bpm.GetPinCount(left_id), 0);
    ASSERT_EQ(bpm.GetPinCount(right_id), 1);
    ++target;
    ASSERT_TRUE(target.IsEnd());
    ASSERT_EQ(bpm.GetPinCount(right_id), 0);
  }
  {
    ScanIterator early(traced, bpm.ReadPage(left_id), 0);
    ASSERT_EQ(bpm.GetPinCount(left_id), 1);
  }
  ASSERT_EQ(bpm.GetPinCount(left_id), 0);
  ScanIterator replaced(traced, bpm.ReadPage(left_id), 0);
  replaced = ScanIterator();
  ASSERT_TRUE(replaced.IsEnd());
  ASSERT_EQ(bpm.GetPinCount(left_id), 0);
}

template <typename TombCount>
class BPlusTreeScanTest : public ::testing::Test {};

using ScanTombCounts = ::testing::Types<std::integral_constant<ssize_t, 0>, std::integral_constant<ssize_t, 1>,
                                        std::integral_constant<ssize_t, 2>, std::integral_constant<ssize_t, 3>,
                                        std::integral_constant<ssize_t, -1>>;
TYPED_TEST_SUITE(BPlusTreeScanTest, ScanTombCounts);

TYPED_TEST(BPlusTreeScanTest, BoundsAndDeletedLeaves) {
  Schema schema({Column("a", TypeId::BIGINT)});
  ScanComparator comparator(&schema);
  for (int leaf_size : {3, 4, 5, 8}) {
    SCOPED_TRACE(leaf_size);
    DiskManagerUnlimitedMemory disk;
    BufferPoolManager bpm(16, &disk);
    BPlusTree<ScanKey, RID, ScanComparator, TypeParam::value> tree("index", bpm.NewPage(), &bpm, comparator, leaf_size,
                                                                   4);
    std::vector<int> keys(200);
    std::iota(keys.begin(), keys.end(), -100);
    std::mt19937 random(445);
    std::shuffle(keys.begin(), keys.end(), random);
    std::map<int, RID> expected;
    for (int key : keys) {
      const RID value(key + 100, key + 200);
      ASSERT_TRUE(tree.Insert(MakeScanKey(key * 2), value));
      expected.emplace(key * 2, value);
    }
    CheckScan(tree, expected);
    for (int key : keys) {
      if (key < -80 || key > 80 || (key >= -20 && key <= 20) || key % 3 == 0) {
        tree.Remove(MakeScanKey(key * 2));
        expected.erase(key * 2);
      }
    }
    CheckScan(tree, expected);
    for (int key = -20; key <= 20; key++) {
      const RID value(500, key + 20);
      ASSERT_TRUE(tree.Insert(MakeScanKey(key * 2), value));
      expected.emplace(key * 2, value);
    }
    CheckScan(tree, expected);
    for (const auto &[key, value] : expected) {
      tree.Remove(MakeScanKey(key));
    }
    expected.clear();
    CheckScan(tree, expected);
    ASSERT_TRUE(tree.Begin().IsEnd());
  }
}

TEST(BPlusTreeIteratorTest, ReadsEachLeafOnce) {
  using Internal = BPlusTreeInternalPage<ScanKey, page_id_t, ScanComparator>;
  Schema schema({Column("a", TypeId::BIGINT)});
  ScanComparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(16, &disk);
  BPlusTree<ScanKey, RID, ScanComparator> tree("index", bpm.NewPage(), &bpm, comparator, 4, 4);
  for (int key = 0; key < 300; key++) {
    ASSERT_TRUE(tree.Insert(MakeScanKey(key), RID(0, key)));
  }
  std::queue<std::pair<page_id_t, int>> pending;
  pending.emplace(tree.GetRootPageId(), 0);
  std::vector<page_id_t> leaves;
  int leaf_depth = 0;
  while (!pending.empty()) {
    const auto [id, depth] = pending.front();
    pending.pop();
    auto guard = bpm.ReadPage(id);
    if (guard.As<BPlusTreePage>()->IsLeafPage()) {
      leaves.push_back(id);
      leaf_depth = depth;
    } else {
      const auto *page = guard.As<Internal>();
      for (int i = 0; i < page->GetSize(); i++) {
        pending.emplace(page->ValueAt(i), depth + 1);
      }
    }
  }
  const auto reads = tree.bpm_->GetReads();
  int expected = 0;
  for (auto iter = tree.Begin(); iter != tree.End(); ++iter) {
    ASSERT_EQ((*iter).first.ToString(), expected++);
  }
  ASSERT_EQ(expected, 300);
  ASSERT_EQ(tree.bpm_->GetReads() - reads, 1 + leaf_depth + leaves.size());
  for (auto id : leaves) {
    const auto pins = bpm.GetPinCount(id);
    ASSERT_TRUE(!pins.has_value() || pins.value() == 0);
  }
}

}
