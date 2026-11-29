#include <atomic>
#include <array>
#include <barrier>
#include <cstddef>
#include <thread>

#include <concurrent_collections/thread_safe_hash_map.hpp>

#include "test_support.hpp"

void run_thread_safe_hash_map_stress_tests() {
  constexpr std::size_t writer_count = 2;
  constexpr std::size_t reader_count = 2;
  constexpr std::size_t values_per_writer = 200;
  constexpr std::size_t total_values = writer_count * values_per_writer;
  concurrent_collections::ThreadSafeHashMap<std::size_t, std::size_t> map(8);
  std::atomic_bool readers_valid = true;
  std::barrier start(static_cast<std::ptrdiff_t>(writer_count + reader_count + 1));

  std::array<std::jthread, writer_count> writers;
  for (std::size_t writer = 0; writer < writer_count; ++writer) {
    writers[writer] = std::jthread([&, writer] {
      start.arrive_and_wait();
      for (std::size_t offset = 0; offset < values_per_writer; ++offset) {
        const auto key = writer * values_per_writer + offset;
        map.insert_or_assign(key, key + 1);
      }
    });
  }
  std::array<std::jthread, reader_count> readers;
  for (std::size_t reader = 0; reader < reader_count; ++reader) {
    readers[reader] = std::jthread([&, reader] {
      start.arrive_and_wait();
      for (std::size_t iteration = 0; iteration < total_values * 4; ++iteration) {
        const auto key = (iteration + reader) % total_values;
        if (const auto value = map.find(key); value && *value != key + 1) {
          readers_valid = false;
        }
        (void)map.contains(key);
      }
    });
  }
  start.arrive_and_wait();
  for (auto& writer : writers) {
    writer.join();
  }
  for (auto& reader : readers) {
    reader.join();
  }
  test_support::expect(readers_valid && map.size() == total_values, "map stress retains the exact final key count");
  for (std::size_t key = 0; key < total_values; ++key) {
    test_support::expect(map.find(key) == key + 1, "map stress retains every final key and value");
  }
}
