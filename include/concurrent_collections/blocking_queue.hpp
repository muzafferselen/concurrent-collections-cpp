#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace concurrent_collections {
template <class T> class BlockingQueue {
public:
  explicit BlockingQueue(std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0) throw std::invalid_argument("queue capacity must be positive");
  }
  BlockingQueue(const BlockingQueue&) = delete;
  BlockingQueue& operator=(const BlockingQueue&) = delete;
  BlockingQueue(BlockingQueue&&) = delete;
  BlockingQueue& operator=(BlockingQueue&&) = delete;

  bool push(T value) { return emplace(std::move(value)); }
  bool try_push(T value) { return try_emplace(std::move(value)); }
  template <class Rep, class Period> bool wait_push_for(const std::chrono::duration<Rep, Period>& timeout, T value) {
    return wait_emplace_for(timeout, std::move(value));
  }
  template <class... Args> bool emplace(Args&&... args) {
    std::unique_lock lock(mutex_);
    not_full_.wait(lock, [this] { return closed_ || queue_.size() < capacity_; });
    if (closed_) return false;
    try {
      queue_.emplace_back(std::forward<Args>(args)...);
    } catch (...) {
      lock.unlock();
      not_full_.notify_one();
      throw;
    }
    lock.unlock(); not_empty_.notify_one(); return true;
  }
  template <class... Args> bool try_emplace(Args&&... args) {
    std::unique_lock lock(mutex_);
    if (closed_ || queue_.size() == capacity_) return false;
    queue_.emplace_back(std::forward<Args>(args)...);
    lock.unlock(); not_empty_.notify_one(); return true;
  }
  template <class Rep, class Period, class... Args> bool wait_emplace_for(const std::chrono::duration<Rep, Period>& timeout, Args&&... args) {
    std::unique_lock lock(mutex_);
    if (!not_full_.wait_for(lock, timeout, [this] { return closed_ || queue_.size() < capacity_; }) || closed_) return false;
    try {
      queue_.emplace_back(std::forward<Args>(args)...);
    } catch (...) {
      lock.unlock();
      not_full_.notify_one();
      throw;
    }
    lock.unlock(); not_empty_.notify_one(); return true;
  }
  std::optional<T> pop() {
    std::unique_lock lock(mutex_);
    not_empty_.wait(lock, [this] { return closed_ || !queue_.empty(); });
    return take_locked(lock);
  }
  std::optional<T> try_pop() {
    std::unique_lock lock(mutex_);
    if (queue_.empty()) return std::nullopt;
    return take_locked(lock);
  }
  template <class Rep, class Period> std::optional<T> wait_pop_for(const std::chrono::duration<Rep, Period>& timeout) {
    std::unique_lock lock(mutex_);
    if (!not_empty_.wait_for(lock, timeout, [this] { return closed_ || !queue_.empty(); })) return std::nullopt;
    return take_locked(lock);
  }
  void close() noexcept { std::lock_guard lock(mutex_); closed_ = true; not_empty_.notify_all(); not_full_.notify_all(); }
  [[nodiscard]] bool is_closed() const { std::lock_guard lock(mutex_); return closed_; }
  [[nodiscard]] bool empty() const { std::lock_guard lock(mutex_); return queue_.empty(); }
  [[nodiscard]] std::size_t size() const { std::lock_guard lock(mutex_); return queue_.size(); }
  [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
private:
  std::optional<T> take_locked(std::unique_lock<std::mutex>& lock) {
    if (queue_.empty()) return std::nullopt;
    const int exception_count = std::uncaught_exceptions();
    struct Completion {
      std::deque<T>& queue;
      std::unique_lock<std::mutex>& lock;
      std::condition_variable& not_empty;
      std::condition_variable& not_full;
      int exception_count;

      ~Completion() noexcept {
        if (std::uncaught_exceptions() == exception_count) {
          queue.pop_front();
          lock.unlock();
          not_full.notify_one();
        } else {
          lock.unlock();
          not_empty.notify_one();
        }
      }
    } completion{queue_, lock, not_empty_, not_full_, exception_count};
    return std::optional<T>{std::in_place, std::move(queue_.front())};
  }
  const std::size_t capacity_; mutable std::mutex mutex_; std::condition_variable not_empty_, not_full_; std::deque<T> queue_; bool closed_ = false;
};
} // namespace concurrent_collections
