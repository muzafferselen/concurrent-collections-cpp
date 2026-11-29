#include <array>
#include <barrier>
#include <exception>
#include <future>
#include <memory>
#include <thread>

#include <concurrent_collections/thread_safe_linked_list.hpp>

#include "test_support.hpp"

namespace {

using concurrent_collections::ThreadSafeLinkedList;
using namespace std::chrono_literals;
using namespace test_support;

void linked_list_consumer_exception_test() {
  ThreadSafeLinkedList<ThrowOnCoordinatedMove> list;
  std::promise<void> release_move;
  auto control = std::make_shared<MoveControl>(release_move.get_future().share());
  auto move_started = control->move_started.get_future();
  std::promise<bool> first_result;
  std::promise<bool> second_result;
  auto first_done = first_result.get_future();
  auto second_done = second_result.get_future();
  std::promise<void> first_entered;
  std::promise<void> second_entered;
  auto first_started = first_entered.get_future();
  auto second_started = second_entered.get_future();
  auto consumer = [&](std::promise<void>& entered, std::promise<bool>& result) {
    try {
      entered.set_value();
      result.set_value(list.pop_front().has_value());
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
      try { release_move.set_value(); } catch (...) {}
    }
    list.close();
  });
  expect_checkpoint(first_started, "first linked list consumer starts the operation");
  expect_checkpoint(second_started, "second linked list consumer starts the operation");
  control->armed = true;
  expect(list.emplace_back(control), "linked list consumer exception setup");
  expect_checkpoint(move_started, "woken linked list consumer reaches throwing move");
  control->armed = false;
  release_move.set_value();
  move_released = true;
  expect(first_done.wait_for(1s) == std::future_status::ready &&
             second_done.wait_for(1s) == std::future_status::ready,
         "throwing linked list consumer wakes another blocked consumer");
  expect(first_done.get() != second_done.get(), "exactly one linked list consumer throws and one succeeds");
}

void linked_list_linearizability_test() {
  ThreadSafeLinkedList<int> list;
  expect(list.push_back(30), "linked list concurrent try_pop setup");
  std::array<std::optional<int>, 2> results;
  std::barrier start(3);
  std::jthread first([&] { start.arrive_and_wait(); results[0] = list.try_pop_front(); });
  std::jthread second([&] { start.arrive_and_wait(); results[1] = list.try_pop_front(); });
  start.arrive_and_wait();
  first.join();
  second.join();
  expect(results[0].has_value() != results[1].has_value(), "exactly one concurrent linked list try_pop receives the value");
  expect((results[0] && *results[0] == 30) || (results[1] && *results[1] == 30),
         "linked list try_pop returns the inserted value");
}

void linked_list_no_elide_return_tests() {
  ThreadSafeLinkedList<ThrowOnSecondMove> list;
  expect(list.emplace_back(), "linked list no-elide setup");
  ThrowOnSecondMove::reset();
  expect(list.pop_front().has_value() && ThrowOnSecondMove::move_count == 1,
         "linked list pop avoids a second return move");
}

void linked_list_close_wakes_all_consumers_test() {
  ThreadSafeLinkedList<int> list;
  std::promise<void> first_entered;
  std::promise<void> second_entered;
  auto first_started = first_entered.get_future();
  auto second_started = second_entered.get_future();
  std::promise<std::optional<int>> first_result;
  std::promise<std::optional<int>> second_result;
  auto first_done = first_result.get_future();
  auto second_done = second_result.get_future();
  auto consumer = [&](std::promise<void>& entered, std::promise<std::optional<int>>& result) {
    entered.set_value();
    result.set_value(list.pop_front());
  };
  std::jthread first(consumer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(consumer, std::ref(second_entered), std::ref(second_result));
  auto cleanup = ScopeExit([&]() noexcept { list.close(); });
  expect_checkpoint(first_started, "first linked list close consumer starts the operation");
  expect_checkpoint(second_started, "second linked list close consumer starts the operation");
  list.close();
  expect(first_done.wait_for(1s) == std::future_status::ready &&
             second_done.wait_for(1s) == std::future_status::ready,
         "linked list close releases all consumers");
  expect(!first_done.get() && !second_done.get(), "closed empty linked list returns empty to all consumers");
}

}  // namespace

void run_thread_safe_linked_list_tests() {
  ThreadSafeLinkedList<int> list;
  expect(list.push_back(1) && list.emplace_back(2) && list.size() == 2, "linked list accepts values");
  expect(list.pop_front() == 1 && list.try_pop_front() == 2 && list.empty(), "linked list is FIFO");
  expect(!list.wait_pop_front_for(5ms), "linked list timeout");

  expect(list.push_back(3) && list.push_back(4), "linked list close-drain setup");
  list.close();
  list.close();
  expect(list.is_closed() && !list.push_back(5), "linked list close is idempotent and rejects writes");
  expect(list.pop_front() == 3 && list.pop_front() == 4 && !list.pop_front(), "linked list drains after close");

  ThreadSafeLinkedList<int> snapshot_list;
  expect(snapshot_list.push_back(6) && snapshot_list.push_back(7), "linked list snapshot setup");
  const auto snapshot = snapshot_list.snapshot();
  expect(snapshot.size() == 2 && snapshot.front() == 6 && snapshot.back() == 7, "linked list snapshot preserves FIFO order");

  ThreadSafeLinkedList<std::unique_ptr<int>> move_only;
  expect(move_only.push_back(std::make_unique<int>(8)), "linked list accepts move-only values");
  const auto value = move_only.pop_front();
  expect(value && *value && **value == 8, "linked list extracts move-only values");
  linked_list_consumer_exception_test();
  linked_list_linearizability_test();
  linked_list_no_elide_return_tests();
  linked_list_close_wakes_all_consumers_test();
}
