#include <cstdint>
#include <cstring>

#include "buffer/buffer_pool_manager.h"
#include "gtest/gtest.h"
#include "storage/disk/disk_manager_memory.h"
#include "storage/page/b_plus_tree_internal_page.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

template <typename PageType>
class BPlusTreeLeafPageTest : public ::testing::Test {};

using LeafPageTypes = ::testing::Types<BPlusTreeLeafPage<GenericKey<4>, RID, GenericComparator<4>>,
                                       BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>>,
                                       BPlusTreeLeafPage<GenericKey<16>, RID, GenericComparator<16>>,
                                       BPlusTreeLeafPage<GenericKey<32>, RID, GenericComparator<32>>,
                                       BPlusTreeLeafPage<GenericKey<64>, RID, GenericComparator<64>>,
                                       BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 1>,
                                       BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 2>,
                                       BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 3>,
                                       BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, -1>>;

TYPED_TEST_SUITE(BPlusTreeLeafPageTest, LeafPageTypes);

TYPED_TEST(BPlusTreeLeafPageTest, FullPageSurvivesEviction) {
  ASSERT_LE(sizeof(TypeParam), BUSTUB_PAGE_SIZE);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(1, &disk);
  const auto page_id = bpm.NewPage();
  auto guard = bpm.WritePage(page_id);
  std::memset(guard.GetDataMut(), 0xff, BUSTUB_PAGE_SIZE);
  auto *page = guard.template AsMut<TypeParam>();
  page->Init();
  ASSERT_TRUE(page->IsLeafPage());
  ASSERT_EQ(page->GetSize(), 0);
  ASSERT_EQ(page->GetNextPageId(), INVALID_PAGE_ID);
  ASSERT_TRUE(page->GetTombstones().empty());
  const int capacity = page->GetMaxSize();
  ASSERT_GT(capacity, 0);
  ASSERT_EQ(page->GetMinSize(), capacity / 2);
  for (int i = 0; i < capacity; i++) {
    decltype(page->KeyAt(0)) key{};
    const int32_t value = i + 1;
    std::memcpy(key.data_, &value, sizeof(value));
    page->SetKeyAt(i, key);
    page->SetValueAt(i, RID(i + 10, i + 20));
    page->ChangeSizeBy(1);
  }
  const auto sibling_id = bpm.NewPage();
  page->SetNextPageId(sibling_id);
  guard.Drop();
  bpm.WritePage(sibling_id).Drop();

  auto read_guard = bpm.ReadPage(page_id);
  const auto *stored = read_guard.template As<TypeParam>();
  ASSERT_EQ(stored->GetSize(), capacity);
  ASSERT_EQ(stored->GetMaxSize(), capacity);
  ASSERT_EQ(stored->GetNextPageId(), sibling_id);
  ASSERT_TRUE(stored->GetTombstones().empty());
  for (int i = 0; i < capacity; i++) {
    decltype(stored->KeyAt(0)) expected{};
    const int32_t value = i + 1;
    std::memcpy(expected.data_, &value, sizeof(value));
    const auto key = stored->KeyAt(i);
    ASSERT_EQ(std::memcmp(key.data_, expected.data_, sizeof(key.data_)), 0);
    ASSERT_EQ(stored->ValueAt(i), RID(i + 10, i + 20));
  }
  read_guard.Drop();

  auto reset_guard = bpm.WritePage(page_id);
  auto *reset = reset_guard.template AsMut<TypeParam>();
  reset->Init(5);
  ASSERT_EQ(reset->GetSize(), 0);
  ASSERT_EQ(reset->GetMaxSize(), 5);
  ASSERT_EQ(reset->GetMinSize(), 2);
  ASSERT_EQ(reset->GetNextPageId(), INVALID_PAGE_ID);
  ASSERT_TRUE(reset->GetTombstones().empty());
}

TEST(BPlusTreePageTest, InternalChildrenSurviveEviction) {
  using InternalPage = BPlusTreeInternalPage<GenericKey<8>, page_id_t, GenericComparator<8>>;
  ASSERT_LE(sizeof(InternalPage), BUSTUB_PAGE_SIZE);
  DiskManagerUnlimitedMemory disk;
  BufferPoolManager bpm(1, &disk);
  const auto page_id = bpm.NewPage();
  auto guard = bpm.WritePage(page_id);
  std::memset(guard.GetDataMut(), 0xff, BUSTUB_PAGE_SIZE);
  auto *page = guard.AsMut<InternalPage>();
  page->Init(5);
  ASSERT_FALSE(page->IsLeafPage());
  ASSERT_EQ(page->GetSize(), 0);
  ASSERT_EQ(page->GetMaxSize(), 5);
  ASSERT_EQ(page->GetMinSize(), 3);
  ASSERT_EQ(page->ValueIndex(10), -1);
  for (int i = 0; i < 5; i++) {
    if (i > 0) {
      GenericKey<8> key;
      key.SetFromInteger(i * 10);
      page->SetKeyAt(i, key);
    }
    page->SetValueAt(i, 10 + i);
  }
  page->SetSize(5);
  guard.Drop();
  bpm.WritePage(bpm.NewPage()).Drop();

  auto read_guard = bpm.ReadPage(page_id);
  const auto *stored = read_guard.As<InternalPage>();
  ASSERT_EQ(stored->GetSize(), 5);
  ASSERT_EQ(stored->ToString(), "(10,20,30,40)");
  for (int i = 0; i < 5; i++) {
    ASSERT_EQ(stored->ValueAt(i), 10 + i);
    ASSERT_EQ(stored->ValueIndex(10 + i), i);
  }
  ASSERT_EQ(stored->ValueIndex(99), -1);
  read_guard.Drop();

  auto write_guard = bpm.WritePage(page_id);
  auto *updated = write_guard.AsMut<InternalPage>();
  updated->ChangeSizeBy(-1);
  ASSERT_EQ(updated->GetSize(), 4);
  ASSERT_EQ(updated->ValueIndex(14), -1);
  updated->SetMaxSize(4);
  ASSERT_EQ(updated->GetMinSize(), 2);
  updated->Init();
  ASSERT_EQ(updated->GetSize(), 0);
  ASSERT_GT(updated->GetMaxSize(), 5);
}

}
