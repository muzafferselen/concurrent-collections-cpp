#include <array>
#include <barrier>
#include <exception>
#include <future>
#include <memory>
#include <optional>
#include <thread>

#include <concurrent_collections/thread_safe_stack.hpp>

#include "test_support.hpp"

namespace {

using concurrent_collections::ThreadSafeStack;
using namespace std::chrono_literals;
using namespace test_support;

void stack_consumer_exception_test() {
  ThreadSafeStack<ThrowOnCoordinatedMove> stack;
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
    } catch (...) {
      result.set_exception(std::current_exception());
    }
  };
  std::jthread first(consumer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(consumer, std::ref(second_entered), std::ref(second_result));
  bool move_released = false;
  auto cleanup = ScopeExit([&]() noexcept {
    if (!move_released) {
      try {
        release_move.set_value();
      } catch (...) {
      }
    }
    stack.close();
  });
  expect_checkpoint(first_started, "first stack consumer starts the operation");
  expect_checkpoint(second_started, "second stack consumer starts the operation");
  control->armed = true;
  expect(stack.emplace(control), "stack consumer exception setup");
  expect_checkpoint(move_started, "woken stack consumer reaches throwing move");
  control->armed = false;
  release_move.set_value();
  move_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready &&
                             second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing stack consumer wakes another blocked consumer");
  expect(first_done.get() != second_done.get(), "exactly one stack consumer throws and one succeeds");
}

void thread_safe_stack_close_drain_and_repeated_shutdown_test() {
  ThreadSafeStack<int> stack;
  expect(stack.push(1) && stack.push(2) && stack.push(3), "stack close-drain setup");
  stack.close();
  stack.close();
  expect(stack.is_closed(), "stack close is idempotent");
  expect(!stack.push(4), "closed stack rejects new values");
  expect(stack.pop() == 3 && stack.pop() == 2 && stack.pop() == 1, "closed stack drains LIFO values");
  expect(!stack.pop() && !stack.wait_pop_for(5ms), "closed drained stack returns empty");
}

void thread_safe_stack_linearizability_test() {
  ThreadSafeStack<int> stack;
  expect(stack.push(30), "stack concurrent try_pop setup");
  std::array<std::optional<int>, 2> pop_results;
  std::barrier pop_start(3);
  std::jthread first_pop([&] { pop_start.arrive_and_wait(); pop_results[0] = stack.try_pop(); });
  std::jthread second_pop([&] { pop_start.arrive_and_wait(); pop_results[1] = stack.try_pop(); });
  pop_start.arrive_and_wait();
  first_pop.join();
  second_pop.join();
  expect(pop_results[0].has_value() != pop_results[1].has_value(), "exactly one concurrent stack try_pop receives the value");
  expect((pop_results[0] && *pop_results[0] == 30) || (pop_results[1] && *pop_results[1] == 30),
         "stack try_pop returns the inserted value");

  std::array<bool, 2> push_results{};
  std::barrier push_start(3);
  std::jthread first_push([&] { push_start.arrive_and_wait(); push_results[0] = stack.push(10); });
  std::jthread second_push([&] { push_start.arrive_and_wait(); push_results[1] = stack.push(20); });
  push_start.arrive_and_wait();
  first_push.join();
  second_push.join();
  expect(push_results[0] && push_results[1], "concurrent stack pushes succeed");
  const auto first_value = stack.pop();
  const auto second_value = stack.pop();
  expect(first_value && second_value && *first_value != *second_value &&
             ((*first_value == 10 && *second_value == 20) || (*first_value == 20 && *second_value == 10)),
         "concurrent stack pushes have a sequential LIFO explanation");
}

void stack_no_elide_return_tests() {
  {
    ThreadSafeStack<ThrowOnSecondMove> stack;
    expect(stack.emplace(), "stack no-elide pop setup");
    ThrowOnSecondMove::reset();
    expect(stack.pop().has_value() && ThrowOnSecondMove::move_count == 1, "stack pop avoids a second return move");
  }
  {
    ThreadSafeStack<ThrowOnSecondMove> stack;
    expect(stack.emplace(), "stack no-elide try_pop setup");
    ThrowOnSecondMove::reset();
    expect(stack.try_pop().has_value() && ThrowOnSecondMove::move_count == 1, "stack try_pop avoids a second return move");
  }
  {
    ThreadSafeStack<ThrowOnSecondMove> stack;
    expect(stack.emplace(), "stack no-elide timed pop setup");
    ThrowOnSecondMove::reset();
    expect(stack.wait_pop_for(1s).has_value() && ThrowOnSecondMove::move_count == 1,
           "stack timed pop avoids a second return move");
  }
}

}  // namespace

void run_thread_safe_stack_tests() {
  ThreadSafeStack<int> stack;
  expect(stack.push(1) && stack.push(2), "stack push");
  expect(stack.pop() == 2 && stack.try_pop() == 1, "stack is LIFO");
  expect(!stack.wait_pop_for(5ms), "stack timeout");

  std::promise<void> started;
  auto ready = started.get_future();
  std::optional<int> closed_pop;
  std::jthread consumer([&] {
    started.set_value();
    closed_pop = stack.pop();
  });
  expect_checkpoint(ready, "stack consumer starts the operation");
  stack.close();
  consumer.join();
  expect(!closed_pop && !stack.push(3), "close wakes stack consumers and rejects pushes");

  ThreadSafeStack<std::unique_ptr<int>> move_only_stack;
  expect(move_only_stack.push(std::make_unique<int>(5)), "stack accepts move-only values");
  auto move_only_value = move_only_stack.pop();
  expect(move_only_value && *move_only_value && **move_only_value == 5, "stack pops move-only values");
  stack_consumer_exception_test();
  thread_safe_stack_close_drain_and_repeated_shutdown_test();
  thread_safe_stack_linearizability_test();
  stack_no_elide_return_tests();
}
