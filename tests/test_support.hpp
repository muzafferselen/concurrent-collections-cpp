#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>

namespace test_support {

using namespace std::chrono_literals;

inline void expect(bool value, const char* message) {
  if (!value) {
    throw std::runtime_error(message);
  }
}

struct ThrowOnConstruction {
  static inline bool should_throw = false;

  explicit ThrowOnConstruction(int) {
    if (should_throw) {
      throw std::runtime_error("construction failure");
    }
  }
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

struct ThrowOnSecondMove {
  static inline int move_count = 0;

  ThrowOnSecondMove() = default;
  ThrowOnSecondMove(const ThrowOnSecondMove&) = delete;
  ThrowOnSecondMove& operator=(const ThrowOnSecondMove&) = delete;

  ThrowOnSecondMove(ThrowOnSecondMove&&) {
    if (++move_count == 2) {
      throw std::runtime_error("unexpected second move");
    }
  }

  ThrowOnSecondMove& operator=(ThrowOnSecondMove&&) = default;

  static void reset() { move_count = 0; }
};

struct CollidingHash {
  std::size_t operator()(int) const noexcept { return 0; }
};

template <class Function>
class ScopeExit {
public:
  explicit ScopeExit(Function function) : function_(std::move(function)) {}
  ScopeExit(const ScopeExit&) = delete;
  ScopeExit& operator=(const ScopeExit&) = delete;

  ~ScopeExit() { function_(); }

private:
  Function function_;
};

template <class Function>
ScopeExit(Function) -> ScopeExit<Function>;

template <class Future>
void expect_checkpoint(Future& future, const char* message) {
  expect(future.wait_for(1s) == std::future_status::ready, message);
}

}  // namespace test_support
