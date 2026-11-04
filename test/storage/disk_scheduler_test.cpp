//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// disk_scheduler_test.cpp
//
// Identification: test/storage/disk_scheduler_test.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <cstring>
#include <future>  // NOLINT
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "common/exception.h"
#include "gtest/gtest.h"
#include "storage/disk/disk_manager_memory.h"
#include "storage/disk/disk_scheduler.h"

namespace bustub {

using bustub::DiskManagerUnlimitedMemory;

// NOLINTNEXTLINE
TEST(DiskSchedulerTest, DISABLED_ScheduleWriteReadPageTest) {
  char buf[BUSTUB_PAGE_SIZE] = {0};
  char data[BUSTUB_PAGE_SIZE] = {0};

  auto dm = std::make_unique<DiskManagerUnlimitedMemory>();
  auto disk_scheduler = std::make_unique<DiskScheduler>(dm.get());

  std::strncpy(data, "A test string.", sizeof(data));

  auto promise1 = disk_scheduler->CreatePromise();
  auto future1 = promise1.get_future();
  auto promise2 = disk_scheduler->CreatePromise();
  auto future2 = promise2.get_future();

  DiskRequest r1{/*is_write=*/true, data, /*page_id=*/0, std::move(promise1)};
  std::vector<DiskRequest> requests1;
  requests1.push_back(std::move(r1));
  disk_scheduler->Schedule(requests1);

  DiskRequest r2{/*is_write=*/false, buf, /*page_id=*/0, std::move(promise2)};
  std::vector<DiskRequest> requests2;
  requests2.push_back(std::move(r2));
  disk_scheduler->Schedule(requests2);

  ASSERT_TRUE(future1.get());
  ASSERT_TRUE(future2.get());
  ASSERT_EQ(std::memcmp(buf, data, sizeof(buf)), 0);

  disk_scheduler = nullptr;  // Call the DiskScheduler destructor to finish all scheduled jobs.
  dm->ShutDown();
}

TEST(DiskSchedulerTest, BatchOrderAndShutdown) {
  DiskManagerUnlimitedMemory disk_manager;
  char first[BUSTUB_PAGE_SIZE] = "first";
  char second[BUSTUB_PAGE_SIZE] = "second";
  char read_first[BUSTUB_PAGE_SIZE] = {};
  char read_second[BUSTUB_PAGE_SIZE] = {};
  std::vector<std::future<bool>> completions;
  {
    DiskScheduler scheduler(&disk_manager);
    std::vector<DiskRequest> requests;
    requests.push_back({true, first, 0, {}});
    requests.push_back({false, read_first, 0, {}});
    requests.push_back({true, second, 0, {}});
    requests.push_back({false, read_second, 0, {}});
    for (auto &request : requests) {
      completions.push_back(request.callback_.get_future());
    }
    scheduler.Schedule(requests);
  }
  for (auto &completion : completions) {
    EXPECT_TRUE(completion.get());
  }
  EXPECT_EQ(0, std::memcmp(first, read_first, BUSTUB_PAGE_SIZE));
  EXPECT_EQ(0, std::memcmp(second, read_second, BUSTUB_PAGE_SIZE));
}

class FailingDiskManager : public DiskManagerUnlimitedMemory {
 public:
  void ReadPage(page_id_t page_id, char *page_data) override {
    if (page_id == 1) {
      throw std::runtime_error("Read failed");
    }
    DiskManagerUnlimitedMemory::ReadPage(page_id, page_data);
  }
};

TEST(DiskSchedulerTest, FailureDoesNotStopWorker) {
  FailingDiskManager disk_manager;
  DiskScheduler scheduler(&disk_manager);
  char data[BUSTUB_PAGE_SIZE] = "saved";
  char result[BUSTUB_PAGE_SIZE] = {};
  std::vector<DiskRequest> requests;
  requests.push_back({false, result, 1, {}});
  requests.push_back({true, data, 0, {}});
  requests.push_back({false, result, 0, {}});
  auto failed = requests[0].callback_.get_future();
  auto written = requests[1].callback_.get_future();
  auto read = requests[2].callback_.get_future();
  scheduler.Schedule(requests);
  EXPECT_THROW(failed.get(), std::runtime_error);
  EXPECT_TRUE(written.get());
  EXPECT_TRUE(read.get());
  EXPECT_EQ(0, std::memcmp(data, result, BUSTUB_PAGE_SIZE));
}

}  // namespace bustub
