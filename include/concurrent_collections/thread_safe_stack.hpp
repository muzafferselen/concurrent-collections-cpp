#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace concurrent_collections {
template <class T> class ThreadSafeStack {
public:
  ThreadSafeStack() = default;
  ThreadSafeStack(const ThreadSafeStack&) = delete; ThreadSafeStack& operator=(const ThreadSafeStack&) = delete;
  ThreadSafeStack(ThreadSafeStack&&) = delete; ThreadSafeStack& operator=(ThreadSafeStack&&) = delete;
  bool push(T value) { return emplace(std::move(value)); }
  template <class... Args> bool emplace(Args&&... args) { std::unique_lock lock(mutex_); if (closed_) return false; values_.emplace_back(std::forward<Args>(args)...); lock.unlock(); available_.notify_one(); return true; }
  std::optional<T> pop() { std::unique_lock lock(mutex_); available_.wait(lock, [this] { return closed_ || !values_.empty(); }); return take_locked(lock); }
  std::optional<T> try_pop() { std::unique_lock lock(mutex_); if (values_.empty()) return std::nullopt; return take_locked(lock); }
  template <class Rep, class Period> std::optional<T> wait_pop_for(const std::chrono::duration<Rep, Period>& timeout) { std::unique_lock lock(mutex_); if (!available_.wait_for(lock, timeout, [this] { return closed_ || !values_.empty(); })) return std::nullopt; return take_locked(lock); }
  void close() noexcept { std::lock_guard lock(mutex_); closed_ = true; available_.notify_all(); }
  [[nodiscard]] bool is_closed() const { std::lock_guard lock(mutex_); return closed_; }
  [[nodiscard]] bool empty() const { std::lock_guard lock(mutex_); return values_.empty(); }
  [[nodiscard]] std::size_t size() const { std::lock_guard lock(mutex_); return values_.size(); }
private:
  std::optional<T> take_locked(std::unique_lock<std::mutex>& lock) {
    if (values_.empty()) return std::nullopt;
    const int exception_count = std::uncaught_exceptions();
    struct Completion {
      std::vector<T>& values;
      std::unique_lock<std::mutex>& lock;
      std::condition_variable& available;
      int exception_count;

      ~Completion() noexcept {
        if (std::uncaught_exceptions() == exception_count) {
          values.pop_back();
          lock.unlock();
        } else {
          lock.unlock();
          available.notify_one();
        }
      }
    } completion{values_, lock, available_, exception_count};
    return std::optional<T>{std::in_place, std::move(values_.back())};
  }
  mutable std::mutex mutex_; std::condition_variable available_; std::vector<T> values_; bool closed_ = false;
};
} // namespace concurrent_collections
