#include <array>
#include <atomic>
#include <barrier>
#include <cstddef>
#include <thread>

#include <concurrent_collections/thread_safe_stack.hpp>

#include "test_support.hpp"

void run_thread_safe_stack_stress_tests() {
  constexpr std::size_t producer_count = 2;
  constexpr std::size_t consumer_count = 2;
  constexpr std::size_t values_per_producer = 200;
  constexpr std::size_t total_values = producer_count * values_per_producer;
  concurrent_collections::ThreadSafeStack<std::size_t> stack;
  std::array<std::atomic_bool, total_values> seen{};
  for (auto& value : seen) {
    value = false;
  }
  std::atomic<std::size_t> consumed = 0;
  std::atomic_bool valid = true;
  std::barrier start(static_cast<std::ptrdiff_t>(producer_count + consumer_count + 1));

  std::array<std::jthread, producer_count> producers;
  for (std::size_t producer = 0; producer < producer_count; ++producer) {
    producers[producer] = std::jthread([&, producer] {
      start.arrive_and_wait();
      for (std::size_t offset = 0; offset < values_per_producer; ++offset) {
        if (!stack.push(producer * values_per_producer + offset)) {
          valid = false;
          return;
        }
      }
    });
  }
  std::array<std::jthread, consumer_count> consumers;
  for (auto& consumer : consumers) {
    consumer = std::jthread([&] {
      start.arrive_and_wait();
      while (const auto value = stack.pop()) {
        if (*value >= total_values || seen[*value].exchange(true)) {
          valid = false;
        } else {
          consumed.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  start.arrive_and_wait();
  for (auto& producer : producers) {
    producer.join();
  }
  stack.close();
  for (auto& consumer : consumers) {
    consumer.join();
  }
  test_support::expect(valid && consumed == total_values, "stack stress preserves every produced value exactly once");
  for (const auto& value : seen) {
    test_support::expect(value, "stack stress observes each produced value");
  }
}
