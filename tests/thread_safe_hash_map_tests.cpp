#include <atomic>
#include <array>
#include <barrier>
#include <memory>
#include <thread>
#include <vector>

#include <concurrent_collections/thread_safe_hash_map.hpp>

#include "test_support.hpp"

namespace {

using concurrent_collections::ThreadSafeHashMap;
using namespace test_support;

void thread_safe_hash_map_linearizability_test() {
  ThreadSafeHashMap<int, int> map(4);
  std::array<bool, 2> insert_results{};
  std::barrier insert_start(3);
  std::jthread first([&] { insert_start.arrive_and_wait(); insert_results[0] = map.insert(7, 70); });
  std::jthread second([&] { insert_start.arrive_and_wait(); insert_results[1] = map.insert(7, 71); });
  insert_start.arrive_and_wait();
  first.join();
  second.join();
  expect(insert_results[0] != insert_results[1], "exactly one concurrent map insert succeeds");
  expect(map.find(7) == (insert_results[0] ? 70 : 71), "map insert winner determines stored value");

  std::array<bool, 2> erase_results{};
  std::barrier erase_start(3);
  std::jthread first_erase([&] { erase_start.arrive_and_wait(); erase_results[0] = map.erase(7); });
  std::jthread second_erase([&] { erase_start.arrive_and_wait(); erase_results[1] = map.erase(7); });
  erase_start.arrive_and_wait();
  first_erase.join();
  second_erase.join();
  expect(erase_results[0] != erase_results[1] && !map.contains(7), "concurrent map erase has a sequential explanation");
}

void thread_safe_hash_map_collision_insert_erase_test() {
  ThreadSafeHashMap<int, int, CollidingHash> map(4);
  std::atomic<bool> operations_ok = true;
  std::barrier start(3);
  auto worker = [&](int first, int last) {
    start.arrive_and_wait();
    for (int key = first; key < last; ++key) {
      if (!map.insert(key, key * 10)) {
        operations_ok = false;
      }
    }
    for (int key = first; key < last; key += 2) {
      if (!map.erase(key)) {
        operations_ok = false;
      }
    }
  };
  std::jthread first(worker, 0, 20);
  std::jthread second(worker, 20, 40);
  start.arrive_and_wait();
  first.join();
  second.join();
  expect(operations_ok, "collision map operations complete successfully");
  expect(map.size() == 20, "collision map retains the expected key count");
  for (int key = 0; key < 40; ++key) {
    if (key % 2 == 0) {
      expect(!map.contains(key), "collision map erased expected key");
    } else {
      expect(map.find(key) == key * 10, "collision map retains expected key and value");
    }
  }
}

}  // namespace

void run_thread_safe_hash_map_tests() {
  bool rejected = false;
  try {
    ThreadSafeHashMap<int, int> invalid(0);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  expect(rejected, "zero stripe count rejected");

  ThreadSafeHashMap<int, int> map(4);
  expect(map.insert(1, 10) && !map.insert(1, 11), "map insert uniqueness");
  expect(map.find(1) == 10 && map.contains(1), "map find and contains");
  expect(!map.insert_or_assign(1, 12) && map.find(1) == 12, "map assign reports replacement");

  std::vector<std::jthread> writers;
  for (int worker = 0; worker < 4; ++worker) {
    writers.emplace_back([&, worker] {
      for (int index = 0; index < 100; ++index) {
        map.insert_or_assign(worker * 100 + index, index);
      }
    });
  }
  for (auto& writer : writers) {
    writer.join();
  }
  expect(map.size() == 400, "concurrent map writes retained");
  const auto copy = map.snapshot();
  expect(copy.size() == 400 && map.erase(1) && !map.contains(1), "map snapshot and erase");
  map.clear();
  expect(map.empty(), "map clear removes all values");
  map.reserve(128);
  expect(map.stripe_count() == 4, "map stripe count remains fixed");

  std::atomic<bool> stop = false;
  std::atomic<bool> reader_ok = true;
  std::jthread reader([&] {
    while (!stop.load()) {
      if (const auto value = map.find(50); value && *value < 0) {
        reader_ok = false;
      }
    }
  });
  std::jthread writer([&] {
    for (int index = 0; index < 200; ++index) {
      map.insert_or_assign(50, index);
    }
  });
  std::jthread maintainer([&] {
    for (int index = 0; index < 10; ++index) {
      (void)map.snapshot();
      map.reserve(256);
    }
  });
  writer.join();
  maintainer.join();
  stop = true;
  reader.join();
  expect(reader_ok, "concurrent map readers see valid values");

  ThreadSafeHashMap<int, std::unique_ptr<int>> move_only(2);
  expect(move_only.insert(4, std::make_unique<int>(4)) && move_only.contains(4) && !move_only.contains(5),
         "map contains supports move-only values");
  thread_safe_hash_map_linearizability_test();
  thread_safe_hash_map_collision_insert_erase_test();
}
