#pragma once

#include <cstddef>
#include <concepts>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace concurrent_collections {
template <class K, class V, class Hash = std::hash<K>, class KeyEqual = std::equal_to<K>> class ThreadSafeHashMap {
  struct Stripe {
    explicit Stripe(const Hash& hash, const KeyEqual& equal) : values(0, hash, equal) {}
    mutable std::shared_mutex mutex;
    std::unordered_map<K, V, Hash, KeyEqual> values;
  };
public:
  explicit ThreadSafeHashMap(std::size_t stripes = 16, Hash hash = {}, KeyEqual equal = {}) : hash_(std::move(hash)) {
    if (stripes == 0) throw std::invalid_argument("stripe count must be positive");
    for (std::size_t index = 0; index < stripes; ++index) stripes_.push_back(std::make_unique<Stripe>(hash_, equal));
  }
  ThreadSafeHashMap(const ThreadSafeHashMap&) = delete; ThreadSafeHashMap& operator=(const ThreadSafeHashMap&) = delete;
  ThreadSafeHashMap(ThreadSafeHashMap&&) = delete; ThreadSafeHashMap& operator=(ThreadSafeHashMap&&) = delete;
  bool insert(K key, V value) { auto& stripe = stripe_for(key); std::unique_lock lock(stripe.mutex); return stripe.values.emplace(std::move(key), std::move(value)).second; }
  bool insert_or_assign(K key, V value) { auto& stripe = stripe_for(key); std::unique_lock lock(stripe.mutex); auto [_, inserted] = stripe.values.insert_or_assign(std::move(key), std::move(value)); return inserted; }
  [[nodiscard]] std::optional<V> find(const K& key) const requires std::copy_constructible<V> { const auto& stripe = stripe_for(key); std::shared_lock lock(stripe.mutex); const auto it = stripe.values.find(key); return it == stripe.values.end() ? std::nullopt : std::optional<V>{it->second}; }
  [[nodiscard]] bool contains(const K& key) const { const auto& stripe = stripe_for(key); std::shared_lock lock(stripe.mutex); return stripe.values.find(key) != stripe.values.end(); }
  bool erase(const K& key) { auto& stripe = stripe_for(key); std::unique_lock lock(stripe.mutex); return stripe.values.erase(key) != 0; }
  void clear() { for_each_locked([](Stripe& stripe) { stripe.values.clear(); }); }
  void reserve(std::size_t count) { const auto each = count / stripes_.size() + (count % stripes_.size() != 0); for_each_locked([each](Stripe& stripe) { stripe.values.reserve(each); }); }
  [[nodiscard]] std::size_t size() const { std::size_t total = 0; for_each_shared_locked([&total](const Stripe& stripe) { total += stripe.values.size(); }); return total; }
  [[nodiscard]] bool empty() const { return size() == 0; }
  [[nodiscard]] std::vector<std::pair<K, V>> snapshot() const requires (std::copy_constructible<K> && std::copy_constructible<V>) { std::vector<std::pair<K, V>> result; for_each_shared_locked([&result](const Stripe& stripe) { result.insert(result.end(), stripe.values.begin(), stripe.values.end()); }); return result; }
  [[nodiscard]] std::size_t stripe_count() const noexcept { return stripes_.size(); }
private:
  Stripe& stripe_for(const K& key) { return *stripes_[hash_(key) % stripes_.size()]; }
  const Stripe& stripe_for(const K& key) const { return *stripes_[hash_(key) % stripes_.size()]; }
  template <class Function> void for_each_locked(Function&& function) { for (auto& stripe : stripes_) { std::unique_lock lock(stripe->mutex); function(*stripe); } }
  template <class Function> void for_each_shared_locked(Function&& function) const { for (const auto& stripe : stripes_) { std::shared_lock lock(stripe->mutex); function(*stripe); } }
  Hash hash_; std::vector<std::unique_ptr<Stripe>> stripes_;
};
} // namespace concurrent_collections
