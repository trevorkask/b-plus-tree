//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree.cpp
//
// Identification: src/storage/index/b_plus_tree.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/index/b_plus_tree.h"
#include "buffer/traced_buffer_pool_manager.h"
#include "storage/index/b_plus_tree_debug.h"

namespace bustub {

FULL_INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, page_id_t header_page_id, BufferPoolManager *buffer_pool_manager,
                          const KeyComparator &comparator, int leaf_max_size, int internal_max_size)
    : bpm_(std::make_shared<TracedBufferPoolManager>(buffer_pool_manager)),
      index_name_(std::move(name)),
      comparator_(std::move(comparator)),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size),
      header_page_id_(header_page_id) {
  WritePageGuard guard = bpm_->WritePage(header_page_id_);
  auto root_page = guard.AsMut<BPlusTreeHeaderPage>();
  root_page->root_page_id_ = INVALID_PAGE_ID;
}

/**
 * @brief Helper function to decide whether current b+tree is empty
 * @return Returns true if this B+ tree has no keys and values.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  ReadPageGuard header = bpm_->ReadPage(header_page_id_);
  return header.As<BPlusTreeHeaderPage>()->root_page_id_ == INVALID_PAGE_ID;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::LeafKeyIndex(const LeafPage *page, const KeyType &key) const -> int {
  int left = 0;
  int right = page->GetSize();
  while (left < right) {
    int mid = left + (right - left) / 2;
    if (comparator_(page->KeyAt(mid), key) < 0) {
      left = mid + 1;
    } else {
      right = mid;
    }
  }
  return left;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::ChildIndex(const InternalPage *page, const KeyType &key) const -> int {
  int left = 1;
  int right = page->GetSize();
  while (left < right) {
    int mid = left + (right - left) / 2;
    if (comparator_(page->KeyAt(mid), key) <= 0) {
      left = mid + 1;
    } else {
      right = mid;
    }
  }
  return left - 1;
}

/*****************************************************************************
 * SEARCH
 *****************************************************************************/
/**
 * @brief Return the only value that associated with input key
 *
 * This method is used for point query
 *
 * @param key input key
 * @param[out] result vector that stores the only value that associated with input key, if the value exists
 * @return : true means key exists
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  ReadPageGuard header = bpm_->ReadPage(header_page_id_);
  const auto root_id = header.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (root_id == INVALID_PAGE_ID) {
    return false;
  }
  ReadPageGuard guard = bpm_->ReadPage(root_id);
  header.Drop();
  while (!guard.As<BPlusTreePage>()->IsLeafPage()) {
    const auto *page = guard.As<InternalPage>();
    ReadPageGuard child = bpm_->ReadPage(page->ValueAt(ChildIndex(page, key)));
    guard = std::move(child);
  }
  const auto *leaf = guard.As<LeafPage>();
  const int index = LeafKeyIndex(leaf, key);
  if (index == leaf->GetSize() || comparator_(leaf->KeyAt(index), key) != 0) {
    return false;
  }
  result->push_back(leaf->ValueAt(index));
  return true;
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
/**
 * @brief Insert constant key & value pair into b+ tree
 *
 * if current tree is empty, start new tree, update root page id and insert
 * entry; otherwise, insert into leaf page.
 *
 * @param key the key to insert
 * @param value the value associated with key
 * @return: since we only support unique key, if user try to insert duplicate
 * keys return false; otherwise, return true.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  Context ctx;
  ctx.header_page_ = bpm_->WritePage(header_page_id_);
  ctx.root_page_id_ = ctx.header_page_->As<BPlusTreeHeaderPage>()->root_page_id_;
  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    const auto root_id = bpm_->NewPage();
    WritePageGuard guard = bpm_->WritePage(root_id);
    auto *leaf = guard.AsMut<LeafPage>();
    leaf->Init(leaf_max_size_);
    leaf->SetKeyAt(0, key);
    leaf->SetValueAt(0, value);
    leaf->SetSize(1);
    ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = root_id;
    ctx.header_page_.reset();
    return true;
  }

  auto release_ancestors = [&ctx]() {
    ctx.header_page_.reset();
    while (!ctx.write_set_.empty()) {
      ctx.write_set_.pop_front();
    }
  };

  WritePageGuard guard = bpm_->WritePage(ctx.root_page_id_);
  while (true) {
    const auto *page = guard.As<BPlusTreePage>();
    const int limit = page->IsLeafPage() ? page->GetMaxSize() - 1 : page->GetMaxSize();
    if (page->GetSize() < limit) {
      release_ancestors();
    }
    ctx.write_set_.push_back(std::move(guard));
    if (page->IsLeafPage()) {
      break;
    }
    const auto *internal = ctx.write_set_.back().As<InternalPage>();
    guard = bpm_->WritePage(internal->ValueAt(ChildIndex(internal, key)));
  }

  auto *leaf = ctx.write_set_.back().AsMut<LeafPage>();
  const int index = LeafKeyIndex(leaf, key);
  if (index < leaf->GetSize() && comparator_(leaf->KeyAt(index), key) == 0) {
    release_ancestors();
    return false;
  }
  for (int i = leaf->GetSize(); i > index; i--) {
    leaf->SetKeyAt(i, leaf->KeyAt(i - 1));
    leaf->SetValueAt(i, leaf->ValueAt(i - 1));
  }
  leaf->SetKeyAt(index, key);
  leaf->SetValueAt(index, value);
  leaf->ChangeSizeBy(1);
  if (leaf->GetSize() < leaf->GetMaxSize()) {
    release_ancestors();
    return true;
  }

  const auto right_id = bpm_->NewPage();
  WritePageGuard right_guard = bpm_->WritePage(right_id);
  auto *right = right_guard.AsMut<LeafPage>();
  right->Init(leaf_max_size_);
  const int mid = leaf->GetSize() / 2;
  const int right_size = leaf->GetSize() - mid;
  for (int i = 0; i < right_size; i++) {
    right->SetKeyAt(i, leaf->KeyAt(mid + i));
    right->SetValueAt(i, leaf->ValueAt(mid + i));
  }
  right->SetSize(right_size);
  right->SetNextPageId(leaf->GetNextPageId());
  leaf->SetSize(mid);
  leaf->SetNextPageId(right_id);
  InsertIntoParent(ctx, ctx.write_set_.back().GetPageId(), right->KeyAt(0), right_id);
  release_ancestors();
  return true;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertIntoParent(Context &ctx, page_id_t left_id, const KeyType &key, page_id_t right_id) {
  KeyType separator = key;
  for (int depth = static_cast<int>(ctx.write_set_.size()) - 2; depth >= 0; depth--) {
    auto &parent_guard = ctx.write_set_[depth];
    auto *parent = parent_guard.AsMut<InternalPage>();
    const int index = parent->ValueIndex(left_id) + 1;
    BUSTUB_ASSERT(index > 0, "Split child is missing from its parent");
    const int size = parent->GetSize();
    if (size < parent->GetMaxSize()) {
      for (int i = size; i > index; i--) {
        parent->SetKeyAt(i, parent->KeyAt(i - 1));
        parent->SetValueAt(i, parent->ValueAt(i - 1));
      }
      parent->SetKeyAt(index, separator);
      parent->SetValueAt(index, right_id);
      parent->ChangeSizeBy(1);
      return;
    }

    const auto sibling_id = bpm_->NewPage();
    WritePageGuard sibling_guard = bpm_->WritePage(sibling_id);
    auto *sibling = sibling_guard.AsMut<InternalPage>();
    sibling->Init(internal_max_size_);
    const int mid = (size + 1) / 2;
    auto merged_key = [&](int i) { return i == index ? separator : parent->KeyAt(i < index ? i : i - 1); };
    auto merged_value = [&](int i) { return i == index ? right_id : parent->ValueAt(i < index ? i : i - 1); };
    const KeyType promoted = merged_key(mid);
    for (int i = mid; i <= size; i++) {
      sibling->SetValueAt(i - mid, merged_value(i));
      if (i > mid) {
        sibling->SetKeyAt(i - mid, merged_key(i));
      }
    }
    sibling->SetSize(size + 1 - mid);
    for (int i = mid - 1; i >= index; i--) {
      parent->SetKeyAt(i, merged_key(i));
      parent->SetValueAt(i, merged_value(i));
    }
    parent->SetSize(mid);
    separator = promoted;
    left_id = parent_guard.GetPageId();
    right_id = sibling_id;
  }

  BUSTUB_ASSERT(ctx.header_page_.has_value(), "Root split requires the header guard");
  const auto root_id = bpm_->NewPage();
  WritePageGuard root_guard = bpm_->WritePage(root_id);
  auto *root = root_guard.AsMut<InternalPage>();
  root->Init(internal_max_size_);
  root->SetValueAt(0, left_id);
  root->SetKeyAt(1, separator);
  root->SetValueAt(1, right_id);
  root->SetSize(2);
  ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = root_id;
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
/**
 * @brief Delete key & value pair associated with input key
 * If current tree is empty, return immediately.
 * If not, User needs to first find the right leaf page as deletion target, then
 * delete entry from leaf page. Remember to deal with redistribute or merge if
 * necessary.
 *
 * @param key input key
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  // Declaration of context instance.
  Context ctx;
  UNIMPLEMENTED("TODO(P2): Add implementation.");
}

/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
/**
 * @brief Input parameter is void, find the leftmost leaf page first, then construct
 * index iterator
 *
 * You may want to implement this while implementing Task #3.
 *
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE { UNIMPLEMENTED("TODO(P2): Add implementation."); }

/**
 * @brief Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE { UNIMPLEMENTED("TODO(P2): Add implementation."); }

/**
 * @brief Input parameter is void, construct an index iterator representing the end
 * of the key/value pair in the leaf node
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { UNIMPLEMENTED("TODO(P2): Add implementation."); }

/**
 * @return Page id of the root of this tree
 *
 * You may want to implement this while implementing Task #3.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  ReadPageGuard header = bpm_->ReadPage(header_page_id_);
  return header.As<BPlusTreeHeaderPage>()->root_page_id_;
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
