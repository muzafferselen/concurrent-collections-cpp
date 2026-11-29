#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

#include <concurrent_collections/blocking_queue.hpp>
#include <concurrent_collections/thread_safe_hash_map.hpp>
#include <concurrent_collections/thread_safe_stack.hpp>

namespace {

constexpr std::size_t workload = 100'000;

template <class Function>
void measure(std::string_view name, Function&& function) {
  const auto start = std::chrono::steady_clock::now();
  const auto operations = function();
  const auto elapsed = std::chrono::steady_clock::now() - start;
  const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
  std::cout << name << ": " << operations << " operations in " << milliseconds << " ms\n";
}

std::size_t benchmark_queue() {
  concurrent_collections::BlockingQueue<std::size_t> queue{256};
  std::atomic<std::size_t> consumed{0};

  std::jthread consumer([&] {
    while (queue.pop().has_value()) {
      consumed.fetch_add(1, std::memory_order_relaxed);
    }
  });
  std::jthread producer([&] {
    for (std::size_t value = 0; value < workload; ++value) {
      if (!queue.push(value)) {
        throw std::runtime_error("queue closed while the benchmark producer was active");
      }
    }
  });

  producer.join();
  queue.close();
  consumer.join();
  if (consumed.load(std::memory_order_relaxed) != workload) {
    throw std::runtime_error("queue benchmark lost work");
  }
  return workload * 2;
}

std::size_t benchmark_stack() {
  concurrent_collections::ThreadSafeStack<std::size_t> stack;
  std::atomic<std::size_t> consumed{0};

  std::jthread consumer([&] {
    while (stack.pop().has_value()) {
      consumed.fetch_add(1, std::memory_order_relaxed);
    }
  });
  std::jthread producer([&] {
    for (std::size_t value = 0; value < workload; ++value) {
      if (!stack.push(value)) {
        throw std::runtime_error("stack closed while the benchmark producer was active");
      }
    }
  });

  producer.join();
  stack.close();
  consumer.join();
  if (consumed.load(std::memory_order_relaxed) != workload) {
    throw std::runtime_error("stack benchmark lost work");
  }
  return workload * 2;
}

std::size_t benchmark_map() {
  concurrent_collections::ThreadSafeHashMap<std::size_t, std::size_t> map{16};
  constexpr std::size_t midpoint = workload / 2;

  {
    std::jthread first_writer([&] {
      for (std::size_t key = 0; key < midpoint; ++key) {
        map.insert_or_assign(key, key);
      }
    });
    std::jthread second_writer([&] {
      for (std::size_t key = midpoint; key < workload; ++key) {
        map.insert_or_assign(key, key);
      }
    });
  }

  std::atomic<std::size_t> found{0};
  const auto read_range = [&](std::size_t first, std::size_t last) {
    for (std::size_t key = first; key < last; ++key) {
      if (map.find(key).has_value()) {
        found.fetch_add(1, std::memory_order_relaxed);
      }
    }
  };
  {
    std::jthread first_reader(read_range, 0, midpoint);
    std::jthread second_reader(read_range, midpoint, workload);
  }

  if (found.load(std::memory_order_relaxed) != workload) {
    throw std::runtime_error("map benchmark could not find inserted work");
  }
  return workload * 2;
}

} // namespace

int main() {
  std::cout << "Local diagnostic benchmark only; results are not portable performance claims.\n";
  measure("BlockingQueue", benchmark_queue);
  measure("ThreadSafeStack", benchmark_stack);
  measure("ThreadSafeHashMap", benchmark_map);
}
