#pragma once

#include <chrono>
#include <condition_variable>
#include <concepts>
#include <cstddef>
#include <exception>
#include <list>
#include <mutex>
#include <optional>
#include <utility>

namespace concurrent_collections {

template <class T>
class ThreadSafeLinkedList {
 public:
  ThreadSafeLinkedList() = default;
  ThreadSafeLinkedList(const ThreadSafeLinkedList&) = delete;
  ThreadSafeLinkedList& operator=(const ThreadSafeLinkedList&) = delete;
  ThreadSafeLinkedList(ThreadSafeLinkedList&&) = delete;
  ThreadSafeLinkedList& operator=(ThreadSafeLinkedList&&) = delete;

  bool push_back(T value) { return emplace_back(std::move(value)); }

  template <class... Args>
  bool emplace_back(Args&&... args) {
    std::unique_lock lock(mutex_);
    if (closed_) return false;
    values_.emplace_back(std::forward<Args>(args)...);
    lock.unlock();
    available_.notify_one();
    return true;
  }

  std::optional<T> pop_front() {
    std::unique_lock lock(mutex_);
    available_.wait(lock, [this] { return closed_ || !values_.empty(); });
    return take_locked(lock);
  }

  std::optional<T> try_pop_front() {
    std::unique_lock lock(mutex_);
    if (values_.empty()) return std::nullopt;
    return take_locked(lock);
  }

  template <class Rep, class Period>
  std::optional<T> wait_pop_front_for(const std::chrono::duration<Rep, Period>& timeout) {
    std::unique_lock lock(mutex_);
    if (!available_.wait_for(lock, timeout, [this] { return closed_ || !values_.empty(); })) return std::nullopt;
    return take_locked(lock);
  }

  void close() noexcept {
    std::unique_lock lock(mutex_);
    closed_ = true;
    lock.unlock();
    available_.notify_all();
  }

  [[nodiscard]] bool is_closed() const {
    std::lock_guard lock(mutex_);
    return closed_;
  }

  [[nodiscard]] bool empty() const {
    std::lock_guard lock(mutex_);
    return values_.empty();
  }

  [[nodiscard]] std::size_t size() const {
    std::lock_guard lock(mutex_);
    return values_.size();
  }

  [[nodiscard]] std::list<T> snapshot() const requires std::copy_constructible<T> {
    std::lock_guard lock(mutex_);
    return values_;
  }

 private:
  std::optional<T> take_locked(std::unique_lock<std::mutex>& lock) {
    if (values_.empty()) return std::nullopt;
    const int exception_count = std::uncaught_exceptions();
    struct Completion {
      std::list<T>& values;
      std::unique_lock<std::mutex>& lock;
      std::condition_variable& available;
      int exception_count;

      ~Completion() noexcept {
        if (std::uncaught_exceptions() == exception_count) {
          values.pop_front();
          lock.unlock();
        } else {
          lock.unlock();
          available.notify_one();
        }
      }
    } completion{values_, lock, available_, exception_count};
    return std::optional<T>{std::in_place, std::move(values_.front())};
  }

  mutable std::mutex mutex_;
  std::condition_variable available_;
  std::list<T> values_;
  bool closed_ = false;
};

}  // namespace concurrent_collections
