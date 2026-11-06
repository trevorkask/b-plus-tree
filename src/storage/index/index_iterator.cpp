//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_iterator.cpp
//
// Identification: src/storage/index/index_iterator.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

/**
 * index_iterator.cpp
 */
#include <cassert>

#include "storage/index/index_iterator.h"

namespace bustub {

/**
 * @note you can change the destructor/constructor method here
 * set your own input parameters
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(std::shared_ptr<TracedBufferPoolManager> bpm, ReadPageGuard guard, int index)
    : bpm_(std::move(bpm)), guard_(std::move(guard)), page_id_(guard_.GetPageId()), index_(index) {
  SkipDeleted();
}

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(IndexIterator &&other) noexcept
    : bpm_(std::move(other.bpm_)),
      guard_(std::move(other.guard_)),
      page_id_(std::exchange(other.page_id_, INVALID_PAGE_ID)),
      index_(std::exchange(other.index_, 0)) {}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator=(IndexIterator &&other) noexcept -> IndexIterator & {
  if (this != &other) {
    guard_ = std::move(other.guard_);
    bpm_ = std::move(other.bpm_);
    page_id_ = std::exchange(other.page_id_, INVALID_PAGE_ID);
    index_ = std::exchange(other.index_, 0);
  }
  return *this;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() = default;  // NOLINT

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() -> bool { return page_id_ == INVALID_PAGE_ID; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> std::pair<const KeyType &, const ValueType &> {
  BUSTUB_ASSERT(!IsEnd(), "Cannot dereference the end iterator");
  return guard_.As<B_PLUS_TREE_LEAF_PAGE_TYPE>()->EntryAt(index_);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  if (!IsEnd()) {
    index_++;
    SkipDeleted();
  }
  return *this;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void INDEXITERATOR_TYPE::SkipDeleted() {
  while (!IsEnd()) {
    const auto *leaf = guard_.As<B_PLUS_TREE_LEAF_PAGE_TYPE>();
    while (index_ < leaf->GetSize() && leaf->IsTombstone(index_)) {
      index_++;
    }
    if (index_ < leaf->GetSize()) {
      return;
    }
    const auto next_id = leaf->GetNextPageId();
    if (next_id == INVALID_PAGE_ID) {
      guard_.Drop();
    } else {
      ReadPageGuard next = bpm_->ReadPage(next_id);
      guard_ = std::move(next);
    }
    page_id_ = next_id;
    index_ = 0;
  }
}

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
