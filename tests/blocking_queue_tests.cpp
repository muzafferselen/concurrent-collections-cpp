#include <array>
#include <barrier>
#include <exception>
#include <future>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include <concurrent_collections/blocking_queue.hpp>

#include "test_support.hpp"

namespace {

using concurrent_collections::BlockingQueue;
using namespace std::chrono_literals;
using namespace test_support;

void queue_producer_exception_test(bool timed) {
  BlockingQueue<ThrowOnCoordinatedConstruction> queue(1);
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
    } catch (...) {
      result.set_exception(std::current_exception());
    }
  };
  std::jthread first(producer, std::ref(first_entered), std::ref(first_result));
  std::jthread second(producer, std::ref(second_entered), std::ref(second_result));
  bool throw_released = false;
  auto cleanup = ScopeExit([&]() noexcept {
    if (!throw_released) {
      try {
        release_throw.set_value();
      } catch (...) {
      }
    }
    queue.close();
  });
  expect_checkpoint(first_started, "first producer starts the operation");
  expect_checkpoint(second_started, "second producer starts the operation");
  control->armed = true;
  expect(queue.pop().has_value(), "producer exception queue frees slot");
  expect_checkpoint(throw_started, "woken producer reaches throwing construction");
  control->armed = false;
  release_throw.set_value();
  throw_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready &&
                             second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing producer wakes another blocked producer");
  expect(first_done.get() != second_done.get(), "exactly one producer throws and one succeeds");
}

void queue_consumer_exception_test() {
  BlockingQueue<ThrowOnCoordinatedMove> queue(1);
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
    queue.close();
  });
  expect_checkpoint(first_started, "first consumer starts the operation");
  expect_checkpoint(second_started, "second consumer starts the operation");
  control->armed = true;
  expect(queue.emplace(control), "consumer exception queue setup");
  expect_checkpoint(move_started, "woken consumer reaches throwing move");
  control->armed = false;
  release_move.set_value();
  move_released = true;
  const bool both_finished = first_done.wait_for(1s) == std::future_status::ready &&
                             second_done.wait_for(1s) == std::future_status::ready;
  expect(both_finished, "throwing consumer wakes another blocked consumer");
  expect(first_done.get() != second_done.get(), "exactly one consumer throws and one succeeds");
}

void blocking_queue_close_drain_and_repeated_shutdown_test() {
  BlockingQueue<int> queue(3);
  expect(queue.push(1) && queue.push(2) && queue.push(3), "queue close-drain setup");
  queue.close();
  queue.close();
  expect(queue.is_closed(), "queue close is idempotent");
  expect(!queue.push(4) && !queue.try_push(4), "closed queue rejects new values");
  expect(queue.pop() == 1 && queue.pop() == 2 && queue.pop() == 3, "closed queue drains FIFO values");
  expect(!queue.pop() && !queue.wait_pop_for(5ms), "closed drained queue returns empty");
}

void blocking_queue_linearizability_test() {
  BlockingQueue<int> queue(1);
  std::array<bool, 2> push_results{};
  std::barrier push_start(3);
  std::jthread first([&] { push_start.arrive_and_wait(); push_results[0] = queue.try_push(10); });
  std::jthread second([&] { push_start.arrive_and_wait(); push_results[1] = queue.try_push(20); });
  push_start.arrive_and_wait();
  first.join();
  second.join();
  expect(push_results[0] != push_results[1], "exactly one concurrent queue try_push succeeds");
  const auto winner = queue.pop();
  expect(winner.has_value() && *winner == (push_results[0] ? 10 : 20) && !queue.try_pop(),
         "queue try_push result has a sequential explanation");

  expect(queue.push(30), "queue concurrent try_pop setup");
  std::array<std::optional<int>, 2> pop_results;
  std::barrier pop_start(3);
  std::jthread first_pop([&] { pop_start.arrive_and_wait(); pop_results[0] = queue.try_pop(); });
  std::jthread second_pop([&] { pop_start.arrive_and_wait(); pop_results[1] = queue.try_pop(); });
  pop_start.arrive_and_wait();
  first_pop.join();
  second_pop.join();
  expect(pop_results[0].has_value() != pop_results[1].has_value(), "exactly one concurrent queue try_pop receives the value");
  expect((pop_results[0] && *pop_results[0] == 30) || (pop_results[1] && *pop_results[1] == 30),
         "queue try_pop returns the inserted value");
}

void queue_no_elide_return_tests() {
  {
    BlockingQueue<ThrowOnSecondMove> queue(1);
    expect(queue.emplace(), "queue no-elide pop setup");
    ThrowOnSecondMove::reset();
    expect(queue.pop().has_value() && ThrowOnSecondMove::move_count == 1, "queue pop avoids a second return move");
  }
  {
    BlockingQueue<ThrowOnSecondMove> queue(1);
    expect(queue.emplace(), "queue no-elide try_pop setup");
    ThrowOnSecondMove::reset();
    expect(queue.try_pop().has_value() && ThrowOnSecondMove::move_count == 1, "queue try_pop avoids a second return move");
  }
  {
    BlockingQueue<ThrowOnSecondMove> queue(1);
    expect(queue.emplace(), "queue no-elide timed pop setup");
    ThrowOnSecondMove::reset();
    expect(queue.wait_pop_for(1s).has_value() && ThrowOnSecondMove::move_count == 1,
           "queue timed pop avoids a second return move");
  }
}

}  // namespace

void run_blocking_queue_tests() {
  bool rejected = false;
  try {
    BlockingQueue<int> invalid(0);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  expect(rejected, "zero queue capacity rejected");

  BlockingQueue<int> queue(2);
  expect(queue.try_push(1) && queue.push(2), "queue push succeeds");
  expect(!queue.try_push(3), "full queue try_push fails");
  expect(queue.pop() == 1 && queue.pop() == 2, "queue is FIFO");
  expect(!queue.wait_pop_for(5ms), "queue timed pop times out");
  {
    BlockingQueue<int> blocking_queue(2);
    expect(blocking_queue.push(6) && blocking_queue.push(7), "queue blocked producer setup");
    std::promise<void> producer_entered;
    auto producer_started = producer_entered.get_future();
    std::promise<bool> producer_result;
    auto producer_done = producer_result.get_future();
    std::jthread producer([&] { producer_entered.set_value(); producer_result.set_value(blocking_queue.push(8)); });
    auto cleanup = ScopeExit([&]() noexcept { blocking_queue.close(); });
    expect_checkpoint(producer_started, "producer starts the operation");
    expect(blocking_queue.pop() == 6, "queue pop wakes producer");
    expect_checkpoint(producer_done, "blocked producer completes after pop");
    expect(producer_done.get(), "blocked producer resumes");
    expect(blocking_queue.pop() == 7 && blocking_queue.pop() == 8, "producer value delivered");
  }
  queue.close();
  expect(!queue.push(8) && !queue.pop(), "closed drained queue rejects and finishes");
  {
    BlockingQueue<int> closing_queue(1);
    expect(closing_queue.push(9), "queue close-sensitive setup");
    std::promise<void> producer_entered;
    auto producer_started = producer_entered.get_future();
    std::promise<bool> completion;
    auto completed = completion.get_future();
    std::jthread closing_producer([&] {
      producer_entered.set_value();
      completion.set_value(closing_queue.push(10));
    });
    auto cleanup = ScopeExit([&]() noexcept { closing_queue.close(); });
    expect_checkpoint(producer_started, "producer starts the close-sensitive operation");
    closing_queue.close();
    expect_checkpoint(completed, "close releases producer");
    expect(!completed.get(), "close rejects producer");
    expect(closing_queue.pop() == 9 && !closing_queue.pop(), "close drains existing values");
  }
  BlockingQueue<int> multi_waiter(1);
  std::barrier gate(4);
  std::array<std::optional<int>, 3> results;
  std::vector<std::jthread> consumers;
  for (int index = 0; index < 3; ++index) {
    consumers.emplace_back([&, index] {
      gate.arrive_and_wait();
      results[index] = multi_waiter.pop();
    });
  }
  gate.arrive_and_wait();
  multi_waiter.close();
  for (auto& consumer : consumers) {
    consumer.join();
  }
  expect(!results[0] && !results[1] && !results[2], "close wakes all empty-queue consumers");

  BlockingQueue<ThrowOnConstruction> exception_queue(1);
  ThrowOnConstruction::should_throw = true;
  bool threw = false;
  try {
    exception_queue.emplace(1);
  } catch (const std::runtime_error&) {
    threw = true;
  }
  ThrowOnConstruction::should_throw = false;
  expect(threw && exception_queue.empty() && exception_queue.emplace(1), "failed emplacement leaves queue usable");

  BlockingQueue<std::unique_ptr<int>> move_only_queue(1);
  expect(move_only_queue.push(std::make_unique<int>(4)), "queue accepts move-only values");
  auto move_only_value = move_only_queue.pop();
  expect(move_only_value && *move_only_value && **move_only_value == 4, "queue pops move-only values");
  queue_producer_exception_test(false);
  queue_producer_exception_test(true);
  queue_consumer_exception_test();
  blocking_queue_close_drain_and_repeated_shutdown_test();
  blocking_queue_linearizability_test();
  queue_no_elide_return_tests();
}
