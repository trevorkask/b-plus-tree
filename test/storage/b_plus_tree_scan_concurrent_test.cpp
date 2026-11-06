#include <atomic>
#include <thread>
#include <type_traits>
#include <vector>

#include "buffer/buffer_pool_manager.h"
#include "catalog/schema.h"
#include "gtest/gtest.h"
#include "storage/b_plus_tree_utils.h"
#include "storage/disk/disk_manager_memory.h"
#include "storage/index/b_plus_tree.h"

namespace bustub {

template <typename TombCount>
class BPlusTreeConcurrentScanTest : public ::testing::Test {};

using ConcurrentTombCounts = ::testing::Types<std::integral_constant<ssize_t, 0>, std::integral_constant<ssize_t, 1>,
                                              std::integral_constant<ssize_t, 3>>;
TYPED_TEST_SUITE(BPlusTreeConcurrentScanTest, ConcurrentTombCounts);

TYPED_TEST(BPlusTreeConcurrentScanTest, StableKeysSurviveSplitsAndMerges) {
  using Key = GenericKey<8>;
  using Comparator = GenericComparator<8>;
  Schema schema({Column("a", TypeId::BIGINT)});
  Comparator comparator(&schema);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(64, &disk);
  BPlusTree<Key, RID, Comparator, TypeParam::value> tree("index", bpm.NewPage(), &bpm, comparator, 8, 4);
  constexpr int count = 400;
  auto make_key = [](int value) {
    Key key;
    key.SetFromInteger(value);
    return key;
  };
  for (int key = 0; key < count; key++) {
    ASSERT_TRUE(tree.Insert(make_key(key), RID(0, key)));
  }

  std::atomic<bool> start{false};
  std::atomic<int> readers_ready{0};
  std::atomic<int> remaining_writers{2};
  std::vector<std::thread> threads;
  for (int writer = 0; writer < 2; writer++) {
    threads.emplace_back([&, writer] {
      while (!start.load()) {
        std::this_thread::yield();
      }
      for (int round = 0; round < 8; round++) {
        for (int key = writer; key < count; key += 2) {
          if (key % 5 != 0) {
            tree.Remove(make_key(key));
          }
        }
        for (int key = count - 2 + writer; key >= 0; key -= 2) {
          if (key % 5 != 0) {
            EXPECT_TRUE(tree.Insert(make_key(key), RID(0, key)));
          }
        }
      }
      remaining_writers.fetch_sub(1);
    });
  }
  for (int reader = 0; reader < 2; reader++) {
    threads.emplace_back([&, reader] {
      readers_ready.fetch_add(1);
      while (!start.load()) {
        std::this_thread::yield();
      }
      const int lower = reader * 107;
      do {
        int previous = lower - 1;
        int next_stable = ((lower + 4) / 5) * 5;
        for (auto iter = tree.Begin(make_key(lower)); !iter.IsEnd(); ++iter) {
          const auto [key, value] = *iter;
          const int actual = static_cast<int>(key.ToString());
          ASSERT_GT(actual, previous);
          ASSERT_LE(actual, next_stable);
          ASSERT_EQ(value, RID(0, actual));
          if (actual == next_stable) {
            next_stable += 5;
          }
          previous = actual;
        }
        ASSERT_GE(next_stable, count);
        for (int key = 0; key < count; key += 5) {
          std::vector<RID> result;
          ASSERT_TRUE(tree.GetValue(make_key(key), &result));
          ASSERT_EQ(result, std::vector<RID>({RID(0, key)}));
        }
      } while (remaining_writers.load() != 0);
    });
  }
  while (readers_ready.load() != 2) {
    std::this_thread::yield();
  }
  start.store(true);
  for (auto &thread : threads) {
    thread.join();
  }

  ASSERT_TRUE((IsTreeValid<Key, RID, Comparator, TypeParam::value>(tree.GetRootPageId(), &bpm, comparator)));
  int expected = 0;
  for (auto iter = tree.Begin(); iter != tree.End(); ++iter) {
    ASSERT_EQ((*iter).first.ToString(), expected);
    ASSERT_EQ((*iter).second, RID(0, expected));
    expected++;
  }
  ASSERT_EQ(expected, count);
}

}
