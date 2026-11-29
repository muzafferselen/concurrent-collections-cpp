#include <atomic>
#include <barrier>
#include <chrono>
#include <exception>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#include "concurrent_collections/blocking_queue.hpp"
#include "concurrent_collections/thread_safe_hash_map.hpp"
#include "concurrent_collections/thread_safe_stack.hpp"

using namespace std::chrono_literals;
void expect(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct ThrowOnConstruction {
  static inline bool should_throw = false;
  explicit ThrowOnConstruction(int) { if (should_throw) throw std::runtime_error("construction failure"); }
};
struct ConstructionControl {
  std::atomic<bool> armed = false;
  std::promise<void> throw_started;
  std::shared_future<void> release_throw;
  explicit ConstructionControl(std::shared_future<void> release) : release_throw(std::move(release)) {}
};
struct ThrowOnCoordinatedConstruction {
  ThrowOnCoordinatedConstruction() = default;
  explicit ThrowOnCoordinatedConstruction(const std::shared_ptr<ConstructionControl>& control) {
    if (control && control->armed.load()) {
      control->throw_started.set_value();
      control->release_throw.wait();
      throw std::runtime_error("coordinated construction failure");
    }
  }
};
struct MoveControl {
  std::atomic<bool> armed = false;
  std::promise<void> move_started;
  std::shared_future<void> release_move;
  explicit MoveControl(std::shared_future<void> release) : release_move(std::move(release)) {}
};
struct ThrowOnCoordinatedMove {
  std::shared_ptr<MoveControl> control;
  ThrowOnCoordinatedMove() = default;
  explicit ThrowOnCoordinatedMove(std::shared_ptr<MoveControl> value) : control(std::move(value)) {}
  ThrowOnCoordinatedMove(const ThrowOnCoordinatedMove&) = delete;
  ThrowOnCoordinatedMove& operator=(const ThrowOnCoordinatedMove&) = delete;
  ThrowOnCoordinatedMove(ThrowOnCoordinatedMove&& other) : control(other.control) {
    if (control && control->armed.load()) {
      control->move_started.set_value();
      control->release_move.wait();
      throw std::runtime_error("coordinated move failure");
    }
  }
  ThrowOnCoordinatedMove& operator=(ThrowOnCoordinatedMove&&) = default;
};

template <class Function> class ScopeExit {
public:
  explicit ScopeExit(Function function) : function_(std::move(function)) {}
  ScopeExit(const ScopeExit&) = delete;
  ScopeExit& operator=(const ScopeExit&) = delete;
  ~ScopeExit() { function_(); }
private:
  Function function_;
};
template <class Function> ScopeExit(Function) -> ScopeExit<Function>;

template <class Future> void expect_checkpoint(Future& future, const char* message) {
  expect(future.wait_for(1s) == std::future_status::ready, message);
}

void queue_producer_exception_test(bool timed) {
  concurrent_collections::BlockingQueue<ThrowOnCoordinatedConstruction> queue(1);
  expect(queue.emplace(), "producer exception queue setup");
  std::promise<void> release_throw;
  auto control = std::make_shared<ConstructionControl>(release_throw.get_future().share());
  auto throw_started = control->throw_started.get_future();
  std::promise<void> first_entered;
  std::promise<void> second_entered;
  auto first_started = first_entered.get_future();
  auto second_started = second_entered.get_future();
  std::promise<bool> first_result;
  std::promise<bool> second_result;
  auto first_done = first_result.get_future();
  auto second_done = second_result.get_future();
  auto producer = [&](std::promise<void>& entered, std::promise<bool>& result) {
    try {
      entered.set_value();
      result.set_value(timed ? queue.wait_emplace_for(5s, control) : queue.emplace(control));
    } catch (const std::runtime_error&) {
      result.set_value(false);
    }
  };
  std::jthread first(producer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(producer, std::ref(second_entered), std::ref(second_result));
  bool throw_released = false;
  auto cleanup = ScopeExit([&]() noexcept {
    queue.close();
    if (!throw_released) {
      try { release_throw.set_value(); } catch (...) {}
    }
  });
  expect_checkpoint(first_started, "first producer enters blocking operation");
  expect_checkpoint(second_started, "second producer enters blocking operation");
  control->armed = true;
  expect(queue.pop().has_value(), "producer exception queue frees slot");
  expect_checkpoint(throw_started, "woken producer reaches throwing construction");
  control->armed = false;
  release_throw.set_value();
  throw_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready && second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing producer wakes another blocked producer");
  const bool first_value = first_done.get();
  const bool second_value = second_done.get();
  expect(first_value != second_value, "exactly one producer throws and one succeeds");
}

void queue_consumer_exception_test() {
  concurrent_collections::BlockingQueue<ThrowOnCoordinatedMove> queue(1);
  std::promise<void> release_move;
  auto control = std::make_shared<MoveControl>(release_move.get_future().share());
  auto move_started = control->move_started.get_future();
  std::promise<void> first_entered;
  std::promise<void> second_entered;
  auto first_started = first_entered.get_future();
  auto second_started = second_entered.get_future();
  std::promise<bool> first_result;
  std::promise<bool> second_result;
  auto first_done = first_result.get_future();
  auto second_done = second_result.get_future();
  auto consumer = [&](std::promise<void>& entered, std::promise<bool>& result) {
    try {
      entered.set_value();
      result.set_value(queue.pop().has_value());
    } catch (const std::runtime_error&) {
      result.set_value(false);
    }
  };
  std::jthread first(consumer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(consumer, std::ref(second_entered), std::ref(second_result));
  bool move_released = false;
  auto cleanup = ScopeExit([&]() noexcept {
    queue.close();
    if (!move_released) {
      try { release_move.set_value(); } catch (...) {}
    }
  });
  expect_checkpoint(first_started, "first consumer enters blocking operation");
  expect_checkpoint(second_started, "second consumer enters blocking operation");
  control->armed = true;
  expect(queue.emplace(control), "consumer exception queue setup");
  expect_checkpoint(move_started, "woken consumer reaches throwing move");
  control->armed = false;
  release_move.set_value();
  move_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready && second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing consumer wakes another blocked consumer");
  const bool first_value = first_done.get();
  const bool second_value = second_done.get();
  expect(first_value != second_value, "exactly one consumer throws and one succeeds");
}

void stack_consumer_exception_test() {
  concurrent_collections::ThreadSafeStack<ThrowOnCoordinatedMove> stack;
  std::promise<void> release_move;
  auto control = std::make_shared<MoveControl>(release_move.get_future().share());
  auto move_started = control->move_started.get_future();
  std::promise<void> first_entered;
  std::promise<void> second_entered;
  auto first_started = first_entered.get_future();
  auto second_started = second_entered.get_future();
  std::promise<bool> first_result;
  std::promise<bool> second_result;
  auto first_done = first_result.get_future();
  auto second_done = second_result.get_future();
  auto consumer = [&](std::promise<void>& entered, std::promise<bool>& result) {
    try {
      entered.set_value();
      result.set_value(stack.pop().has_value());
    } catch (const std::runtime_error&) {
      result.set_value(false);
    }
  };
  std::jthread first(consumer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(consumer, std::ref(second_entered), std::ref(second_result));
  bool move_released = false;
  auto cleanup = ScopeExit([&]() noexcept {
    stack.close();
    if (!move_released) {
      try { release_move.set_value(); } catch (...) {}
    }
  });
  expect_checkpoint(first_started, "first stack consumer enters blocking operation");
  expect_checkpoint(second_started, "second stack consumer enters blocking operation");
  control->armed = true;
  expect(stack.emplace(control), "stack consumer exception setup");
  expect_checkpoint(move_started, "woken stack consumer reaches throwing move");
  control->armed = false;
  release_move.set_value();
  move_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready && second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing stack consumer wakes another blocked consumer");
  const bool first_value = first_done.get();
  const bool second_value = second_done.get();
  expect(first_value != second_value, "exactly one stack consumer throws and one succeeds");
}

void queue_tests() {
  bool rejected = false; try { concurrent_collections::BlockingQueue<int> invalid(0); } catch (const std::invalid_argument&) { rejected = true; } expect(rejected, "zero queue capacity rejected");
  concurrent_collections::BlockingQueue<int> queue(2); expect(queue.try_push(1) && queue.push(2), "push succeeds"); expect(!queue.try_push(3), "full try_push fails"); expect(queue.pop() == 1 && queue.pop() == 2, "queue is FIFO"); expect(!queue.wait_pop_for(5ms), "timed pop times out");
  {
    concurrent_collections::BlockingQueue<int> blocking_queue(2);
    expect(blocking_queue.push(6) && blocking_queue.push(7), "fill queue");
    std::promise<void> producer_entered;
    auto producer_started = producer_entered.get_future();
    std::promise<bool> producer_result;
    auto producer_done = producer_result.get_future();
    std::jthread producer([&] { producer_entered.set_value(); producer_result.set_value(blocking_queue.push(8)); });
    auto cleanup = ScopeExit([&]() noexcept { blocking_queue.close(); });
    expect_checkpoint(producer_started, "producer enters blocking operation");
    expect(blocking_queue.pop() == 6, "pop wakes producer");
    expect_checkpoint(producer_done, "blocked producer completes after pop");
    expect(producer_done.get(), "blocked producer resumes");
    expect(blocking_queue.pop() == 7 && blocking_queue.pop() == 8, "producer value delivered");
  }
  queue.close(); expect(!queue.push(8) && !queue.pop(), "closed drained queue rejects and finishes");
  {
    concurrent_collections::BlockingQueue<int> closing_queue(1);
    expect(closing_queue.push(9), "queue setup");
    std::promise<void> producer_entered;
    auto producer_started = producer_entered.get_future();
    std::promise<bool> completion;
    auto completed = completion.get_future();
    std::jthread closing_producer([&] { producer_entered.set_value(); completion.set_value(closing_queue.push(10)); });
    auto cleanup = ScopeExit([&]() noexcept { closing_queue.close(); });
    expect_checkpoint(producer_started, "producer enters close-sensitive operation");
    closing_queue.close();
    expect_checkpoint(completed, "close releases producer");
    expect(!completed.get(), "close rejects producer");
    expect(closing_queue.pop() == 9 && !closing_queue.pop(), "close drains existing values");
  }
  concurrent_collections::BlockingQueue<int> multi_waiter(1); std::barrier gate(4); std::optional<int> results[3]; std::vector<std::jthread> consumers; for (int index = 0; index < 3; ++index) consumers.emplace_back([&, index] { gate.arrive_and_wait(); results[index] = multi_waiter.pop(); }); gate.arrive_and_wait(); multi_waiter.close(); for (auto& consumer : consumers) consumer.join(); expect(!results[0] && !results[1] && !results[2], "close wakes all empty-queue consumers");
  concurrent_collections::BlockingQueue<ThrowOnConstruction> exception_queue(1); ThrowOnConstruction::should_throw = true; bool threw = false; try { exception_queue.emplace(1); } catch (const std::runtime_error&) { threw = true; } ThrowOnConstruction::should_throw = false; expect(threw && exception_queue.empty() && exception_queue.emplace(1), "failed emplacement leaves queue usable");
  concurrent_collections::BlockingQueue<std::unique_ptr<int>> move_only_queue(1); expect(move_only_queue.push(std::make_unique<int>(4)), "queue accepts move-only values"); auto move_only_value = move_only_queue.pop(); expect(move_only_value && *move_only_value && **move_only_value == 4, "queue pops move-only values");
  queue_producer_exception_test(false);
  queue_producer_exception_test(true);
  queue_consumer_exception_test();
}
void stack_tests() {
  concurrent_collections::ThreadSafeStack<int> stack; expect(stack.push(1) && stack.push(2), "stack push"); expect(stack.pop() == 2 && stack.try_pop() == 1, "stack is LIFO"); expect(!stack.wait_pop_for(5ms), "stack timeout");
  std::promise<void> started; auto ready = started.get_future(); std::optional<int> closed_pop; std::jthread consumer([&] { started.set_value(); closed_pop = stack.pop(); }); ready.wait(); stack.close(); consumer.join(); expect(!closed_pop && !stack.push(3), "close wakes consumers and rejects pushes");
  concurrent_collections::ThreadSafeStack<std::unique_ptr<int>> move_only_stack; expect(move_only_stack.push(std::make_unique<int>(5)), "stack accepts move-only values"); auto move_only_value = move_only_stack.pop(); expect(move_only_value && *move_only_value && **move_only_value == 5, "stack pops move-only values");
  stack_consumer_exception_test();
}
void map_tests() {
  bool rejected = false; try { concurrent_collections::ThreadSafeHashMap<int, int> invalid(0); } catch (const std::invalid_argument&) { rejected = true; } expect(rejected, "zero stripe count rejected");
  concurrent_collections::ThreadSafeHashMap<int, int> map(4); expect(map.insert(1, 10) && !map.insert(1, 11), "insert uniqueness"); expect(map.find(1) == 10 && map.contains(1), "find and contains"); expect(!map.insert_or_assign(1, 12) && map.find(1) == 12, "assign reports replacement");
  std::vector<std::jthread> writers; for (int worker = 0; worker < 4; ++worker) writers.emplace_back([&, worker] { for (int i = 0; i < 100; ++i) map.insert_or_assign(worker * 100 + i, i); }); for (auto& writer : writers) writer.join(); expect(map.size() == 400, "concurrent writes retained"); auto copy = map.snapshot(); expect(copy.size() == 400 && map.erase(1) && !map.contains(1), "snapshot and erase"); map.clear(); expect(map.empty(), "clear removes all values"); map.reserve(128); expect(map.stripe_count() == 4, "stripe count remains fixed");
  std::atomic<bool> stop = false; std::atomic<bool> reader_ok = true; std::jthread reader([&] { while (!stop.load()) { if (auto value = map.find(50); value && *value < 0) reader_ok = false; } }); std::jthread writer([&] { for (int i = 0; i < 200; ++i) map.insert_or_assign(50, i); }); std::jthread maintainer([&] { for (int i = 0; i < 10; ++i) { (void)map.snapshot(); map.reserve(256); } }); writer.join(); maintainer.join(); stop = true; reader.join(); expect(reader_ok, "concurrent map readers see valid values");
  concurrent_collections::ThreadSafeHashMap<int, std::unique_ptr<int>> move_only(2); expect(move_only.insert(4, std::make_unique<int>(4)) && move_only.contains(4) && !move_only.contains(5), "contains supports move-only values");
}
int main() { try { queue_tests(); stack_tests(); map_tests(); std::cout << "All tests passed\n"; return 0; } catch (const std::exception& error) { std::cerr << "Test failure: " << error.what() << '\n'; return 1; } }
