#include <atomic>
#include <chrono>
#include <exception>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

#include "concurrent_collections/blocking_queue.hpp"
#include "concurrent_collections/thread_safe_hash_map.hpp"
#include "concurrent_collections/thread_safe_stack.hpp"

using namespace std::chrono_literals;
void expect(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

void queue_tests() {
  bool rejected = false; try { concurrent_collections::BlockingQueue<int> invalid(0); } catch (const std::invalid_argument&) { rejected = true; } expect(rejected, "zero queue capacity rejected");
  concurrent_collections::BlockingQueue<int> queue(2); expect(queue.try_push(1) && queue.push(2), "push succeeds"); expect(!queue.try_push(3), "full try_push fails"); expect(queue.pop() == 1 && queue.pop() == 2, "queue is FIFO"); expect(!queue.wait_pop_for(5ms), "timed pop times out");
  expect(queue.push(6) && queue.push(7), "fill queue"); std::promise<void> started; auto ready = started.get_future(); std::jthread producer([&] { started.set_value(); expect(queue.push(8), "blocked producer resumes"); }); ready.wait(); expect(queue.pop() == 6, "pop wakes producer"); producer.join(); expect(queue.pop() == 7 && queue.pop() == 8, "producer value delivered");
  queue.close(); expect(!queue.push(8) && !queue.pop(), "closed drained queue rejects and finishes");
  concurrent_collections::BlockingQueue<int> closing_queue(1); expect(closing_queue.push(9), "queue setup"); std::promise<bool> completion; auto completed = completion.get_future(); std::jthread closing_producer([&] { completion.set_value(closing_queue.push(10)); }); expect(completed.wait_for(5ms) == std::future_status::timeout, "full queue blocks producer"); closing_queue.close(); expect(!completed.get(), "close releases producer"); closing_producer.join(); expect(closing_queue.pop() == 9 && !closing_queue.pop(), "close drains existing values");
}
void stack_tests() {
  concurrent_collections::ThreadSafeStack<int> stack; expect(stack.push(1) && stack.push(2), "stack push"); expect(stack.pop() == 2 && stack.try_pop() == 1, "stack is LIFO"); expect(!stack.wait_pop_for(5ms), "stack timeout");
  std::promise<void> started; auto ready = started.get_future(); std::optional<int> closed_pop; std::jthread consumer([&] { started.set_value(); closed_pop = stack.pop(); }); ready.wait(); stack.close(); consumer.join(); expect(!closed_pop && !stack.push(3), "close wakes consumers and rejects pushes");
}
void map_tests() {
  bool rejected = false; try { concurrent_collections::ThreadSafeHashMap<int, int> invalid(0); } catch (const std::invalid_argument&) { rejected = true; } expect(rejected, "zero stripe count rejected");
  concurrent_collections::ThreadSafeHashMap<int, int> map(4); expect(map.insert(1, 10) && !map.insert(1, 11), "insert uniqueness"); expect(map.find(1) == 10 && map.contains(1), "find and contains"); expect(!map.insert_or_assign(1, 12) && map.find(1) == 12, "assign reports replacement");
  std::vector<std::jthread> writers; for (int worker = 0; worker < 4; ++worker) writers.emplace_back([&, worker] { for (int i = 0; i < 100; ++i) map.insert_or_assign(worker * 100 + i, i); }); for (auto& writer : writers) writer.join(); expect(map.size() == 400, "concurrent writes retained"); auto copy = map.snapshot(); expect(copy.size() == 400 && map.erase(1) && !map.contains(1), "snapshot and erase"); map.clear(); expect(map.empty(), "clear removes all values"); map.reserve(128); expect(map.stripe_count() == 4, "stripe count remains fixed");
  std::atomic<bool> stop = false; std::atomic<bool> reader_ok = true; std::jthread reader([&] { while (!stop.load()) { if (auto value = map.find(50); value && *value < 0) reader_ok = false; } }); std::jthread writer([&] { for (int i = 0; i < 200; ++i) map.insert_or_assign(50, i); }); std::jthread maintainer([&] { for (int i = 0; i < 10; ++i) { (void)map.snapshot(); map.reserve(256); } }); writer.join(); maintainer.join(); stop = true; reader.join(); expect(reader_ok, "concurrent map readers see valid values");
}
int main() { try { queue_tests(); stack_tests(); map_tests(); std::cout << "All tests passed\n"; return 0; } catch (const std::exception& error) { std::cerr << "Test failure: " << error.what() << '\n'; return 1; } }
