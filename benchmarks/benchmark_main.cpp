#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <unordered_map>
#include <vector>

#include <concurrent_collections/blocking_queue.hpp>
#include <concurrent_collections/thread_safe_hash_map.hpp>
#include <concurrent_collections/thread_safe_stack.hpp>

namespace {

using Clock = std::chrono::steady_clock;

enum class Collection { queue, stack, map, all };
enum class Implementation { collection, baseline, both };
enum class Scenario { throughput, contention, mixed, scalability, all };
enum class Format { csv, json, both };

struct Config {
  Collection collection = Collection::all;
  Implementation implementation = Implementation::both;
  Scenario scenario = Scenario::all;
  std::size_t workers = std::max(1U, std::thread::hardware_concurrency());
  std::size_t workload = 100'000;
  std::size_t capacity = 1'024;
  std::size_t stripes = 16;
  std::size_t read_percent = 80;
  bool high_contention = true;
  std::size_t element_size = 64;
  std::size_t warmup = 1;
  std::size_t repetitions = 5;
  std::uint64_t seed = 42;
  std::size_t latency_period = 1'024;
  Format format = Format::both;
  std::optional<std::filesystem::path> output;
};

struct Payload {
  std::uint64_t id = 0;
  std::array<std::byte, 256> bytes{};
};

struct alignas(64) WorkerResult {
  std::uint64_t successful = 0;
  std::uint64_t failed = 0;
  std::uint64_t fingerprint_sum = 0;
  std::uint64_t fingerprint_xor = 0;
  std::vector<std::uint64_t> samples_ns;
};

struct Result {
  std::string collection;
  std::string implementation;
  std::string scenario;
  std::size_t workers = 0;
  std::size_t repetition = 0;
  std::uint64_t elapsed_ns = 0;
  std::uint64_t successful = 0;
  std::uint64_t failed = 0;
  std::uint64_t samples = 0;
  std::uint64_t p50 = 0;
  std::uint64_t p95 = 0;
  std::uint64_t p99 = 0;
  std::uint64_t maximum = 0;
  double throughput = 0.0;
  bool valid = false;
  std::string message;
};

struct Aggregate {
  std::string collection;
  std::string implementation;
  std::string scenario;
  std::size_t workers = 0;
  double minimum = 0.0;
  double maximum = 0.0;
  double mean = 0.0;
  double median = 0.0;
  double stddev = 0.0;
  double coefficient_of_variation = 0.0;
  double speedup = 0.0;
  double efficiency = 0.0;
};

[[noreturn]] void usage_error(const std::string& message) { throw std::invalid_argument(message); }

std::size_t parse_size(std::string_view value, std::string_view name) {
  std::size_t consumed = 0;
  unsigned long long parsed = 0;
  try { parsed = std::stoull(std::string(value), &consumed); } catch (...) { usage_error("invalid " + std::string(name)); }
  if (consumed != value.size() || parsed > std::numeric_limits<std::size_t>::max()) usage_error("invalid " + std::string(name));
  return static_cast<std::size_t>(parsed);
}

std::uint64_t parse_u64(std::string_view value, std::string_view name) {
  std::size_t consumed = 0;
  unsigned long long parsed = 0;
  try { parsed = std::stoull(std::string(value), &consumed); } catch (...) { usage_error("invalid " + std::string(name)); }
  if (consumed != value.size()) usage_error("invalid " + std::string(name));
  return static_cast<std::uint64_t>(parsed);
}

template <class Enum>
Enum parse_enum(std::string_view value, std::initializer_list<std::pair<std::string_view, Enum>> choices, std::string_view name) {
  for (const auto& [text, result] : choices) if (value == text) return result;
  usage_error("invalid " + std::string(name));
}

void print_help() {
  std::cout << "concurrent-collections local diagnostic benchmark\n\n"
            << "--collection queue|stack|map|all          (default all)\n"
            << "--implementation collection|baseline|both (default both)\n"
            << "--scenario throughput|contention|mixed|scalability|all (default all)\n"
            << "--workers N --workload N --capacity N --stripes N --read-percent 0..100\n"
            << "--contention low|high --element-size 1..256 --warmup N --repetitions N\n"
            << "--seed N --latency-sample-period N --format csv|json|both --output PATH\n\n"
            << "Results are local diagnostics, not portable performance claims. --output requires an existing parent directory.\n";
}

Config parse_args(int argc, char** argv) {
  Config config;
  std::map<std::string, bool> seen;
  for (int index = 1; index < argc; ++index) {
    const std::string flag = argv[index];
    if (flag == "--help") { print_help(); std::exit(0); }
    if (!flag.starts_with("--") || ++index == argc) usage_error("expected a value after " + flag);
    if (seen[flag]) usage_error("duplicate option " + flag);
    seen[flag] = true;
    const std::string_view value = argv[index];
    if (flag == "--collection") config.collection = parse_enum<Collection>(value, {{"queue", Collection::queue}, {"stack", Collection::stack}, {"map", Collection::map}, {"all", Collection::all}}, flag);
    else if (flag == "--implementation") config.implementation = parse_enum<Implementation>(value, {{"collection", Implementation::collection}, {"baseline", Implementation::baseline}, {"both", Implementation::both}}, flag);
    else if (flag == "--scenario") config.scenario = parse_enum<Scenario>(value, {{"throughput", Scenario::throughput}, {"contention", Scenario::contention}, {"mixed", Scenario::mixed}, {"scalability", Scenario::scalability}, {"all", Scenario::all}}, flag);
    else if (flag == "--workers") config.workers = parse_size(value, flag);
    else if (flag == "--workload") config.workload = parse_size(value, flag);
    else if (flag == "--capacity") config.capacity = parse_size(value, flag);
    else if (flag == "--stripes") config.stripes = parse_size(value, flag);
    else if (flag == "--read-percent") config.read_percent = parse_size(value, flag);
    else if (flag == "--contention") config.high_contention = parse_enum<bool>(value, {{"low", false}, {"high", true}}, flag);
    else if (flag == "--element-size") config.element_size = parse_size(value, flag);
    else if (flag == "--warmup") config.warmup = parse_size(value, flag);
    else if (flag == "--repetitions") config.repetitions = parse_size(value, flag);
    else if (flag == "--seed") config.seed = parse_u64(value, flag);
    else if (flag == "--latency-sample-period") config.latency_period = parse_size(value, flag);
    else if (flag == "--format") config.format = parse_enum<Format>(value, {{"csv", Format::csv}, {"json", Format::json}, {"both", Format::both}}, flag);
    else if (flag == "--output") config.output = std::filesystem::path(value);
    else usage_error("unknown option " + flag);
  }
  if (!config.workers || !config.workload || !config.capacity || !config.stripes || config.read_percent > 100 || !config.element_size || config.element_size > 256 || !config.repetitions || !config.latency_period) usage_error("one or more numeric options are outside their valid range");
  if ((config.collection == Collection::queue || config.collection == Collection::stack || config.collection == Collection::all) && config.workers < 2) usage_error("queue and stack benchmarks require at least two workers");
  if (config.collection == Collection::map && config.scenario == Scenario::throughput) usage_error("map does not support the throughput scenario; use mixed, contention, scalability, or all");
  if (config.format == Format::both && !config.output) usage_error("--format both requires --output so CSV and JSON remain individually parseable");
  if (config.output) {
    const auto parent = config.output->has_parent_path() ? config.output->parent_path() : std::filesystem::path{"."};
    std::error_code error;
    if (!std::filesystem::is_directory(parent, error) || error) usage_error("output parent directory does not exist: " + parent.string());
  }
  return config;
}

std::string json_escape(std::string_view text) {
  std::string escaped;
  for (const char ch : text) {
    switch (ch) { case '\\': escaped += "\\\\"; break; case '"': escaped += "\\\""; break; case '\n': escaped += "\\n"; break; case '\r': escaped += "\\r"; break; case '\t': escaped += "\\t"; break; default: escaped += ch; }
  }
  return escaped;
}

std::string csv_quote(std::string_view text) {
  std::string quoted{"\""};
  for (char ch : text) { if (ch == '"') quoted += '"'; quoted += ch; }
  return quoted + '"';
}

std::uint64_t percentile(std::vector<std::uint64_t>& values, unsigned percent) {
  if (values.empty()) return 0;
  std::sort(values.begin(), values.end());
  const auto index = (values.size() * percent + 99) / 100 - 1;
  return values[std::min(index, values.size() - 1)];
}

std::vector<Aggregate> aggregate_results(const std::vector<Result>& results) {
  std::map<std::string, std::vector<double>> groups;
  std::map<std::string, const Result*> representatives;
  for (const auto& result : results) {
    if (!result.valid) continue;
    const auto key = result.collection + "\n" + result.implementation + "\n" + result.scenario + "\n" + std::to_string(result.workers);
    groups[key].push_back(result.throughput);
    representatives.try_emplace(key, &result);
  }
  std::vector<Aggregate> aggregates;
  std::map<std::string, double> one_worker_throughput;
  for (const auto& [key, values] : groups) {
    const auto* representative = representatives.at(key);
    if (representative->workers != 1) continue;
    one_worker_throughput[representative->collection + "\n" + representative->implementation + "\n" + representative->scenario] = std::accumulate(values.begin(), values.end(), 0.0) / values.size();
  }
  for (auto& [key, values] : groups) {
    std::sort(values.begin(), values.end());
    const auto* representative = representatives.at(key);
    const double mean = std::accumulate(values.begin(), values.end(), 0.0) / values.size();
    double squares = 0.0; for (const auto value : values) squares += (value - mean) * (value - mean);
    const double stddev = values.size() > 1 ? std::sqrt(squares / static_cast<double>(values.size() - 1)) : 0.0;
    Aggregate aggregate{representative->collection, representative->implementation, representative->scenario, representative->workers, values.front(), values.back(), mean, values[values.size() / 2], stddev, mean == 0.0 ? 0.0 : (stddev / mean) * 100.0};
    const auto base = one_worker_throughput.find(aggregate.collection + "\n" + aggregate.implementation + "\n" + aggregate.scenario);
    if (base != one_worker_throughput.end() && base->second > 0.0) { aggregate.speedup = aggregate.mean / base->second; aggregate.efficiency = aggregate.speedup / aggregate.workers; }
    aggregates.push_back(std::move(aggregate));
  }
  return aggregates;
}

Payload payload(std::uint64_t id, std::size_t bytes) {
  Payload value; value.id = id;
  for (std::size_t index = 0; index < bytes; ++index) value.bytes[index] = static_cast<std::byte>((id + index) & 0xffU);
  return value;
}

template <class Push, class Pop, class Close>
Result run_linear_collection(const Config& config, std::string collection, std::string implementation, std::string scenario, std::size_t workers, Push&& push, Pop&& pop, Close&& close, std::size_t repetition) {
  const std::size_t producers = std::max<std::size_t>(1, workers / 2);
  const std::size_t consumers = std::max<std::size_t>(1, workers - producers);
  const std::size_t total = producers * config.workload;
  const std::size_t active_workers = producers + consumers;
  std::vector<WorkerResult> results(active_workers);
  std::barrier start(static_cast<std::ptrdiff_t>(active_workers + 1));
  std::vector<std::jthread> threads;
  threads.reserve(active_workers);
  for (std::size_t worker = 0; worker < producers; ++worker) threads.emplace_back([&, worker] {
    start.arrive_and_wait();
    auto& result = results[worker];
    for (std::size_t op = 0; op < config.workload; ++op) {
      const auto id = worker * config.workload + op;
      const bool sampled = op % config.latency_period == worker % config.latency_period;
      const auto before = sampled ? Clock::now() : Clock::time_point{};
      if (push(payload(id, config.element_size))) { ++result.successful; result.fingerprint_sum += id; result.fingerprint_xor ^= id; } else ++result.failed;
      if (sampled) result.samples_ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - before).count());
    }
  });
  for (std::size_t consumer = 0; consumer < consumers; ++consumer) threads.emplace_back([&, consumer] {
    start.arrive_and_wait();
    auto& result = results[producers + consumer];
    while (true) {
      const auto op = result.successful + result.failed;
      const bool sampled = op % config.latency_period == (producers + consumer) % config.latency_period;
      const auto before = sampled ? Clock::now() : Clock::time_point{};
      auto value = pop();
      if (sampled) result.samples_ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - before).count());
      if (!value) break;
      ++result.successful; result.fingerprint_sum += value->id; result.fingerprint_xor ^= value->id;
    }
  });
  const auto begin = Clock::now();
  start.arrive_and_wait();
  for (std::size_t index = 0; index < producers; ++index) threads[index].join();
  close();
  for (std::size_t index = producers; index < active_workers; ++index) threads[index].join();
  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
  Result output{std::move(collection), std::move(implementation), std::move(scenario), workers, repetition};
  output.elapsed_ns = static_cast<std::uint64_t>(elapsed);
  std::uint64_t sum = 0, xor_value = 0; std::vector<std::uint64_t> samples;
  for (const auto& worker : results) { output.successful += worker.successful; output.failed += worker.failed; sum += worker.fingerprint_sum; xor_value ^= worker.fingerprint_xor; samples.insert(samples.end(), worker.samples_ns.begin(), worker.samples_ns.end()); }
  output.samples = samples.size(); output.p50 = percentile(samples, 50); output.p95 = percentile(samples, 95); output.p99 = percentile(samples, 99); output.maximum = samples.empty() ? 0 : *std::max_element(samples.begin(), samples.end());
  const auto expected_sum = total * (total - 1) / 2;
  std::uint64_t expected_xor = 0; for (std::uint64_t value = 0; value < total; ++value) expected_xor ^= value;
  output.valid = output.failed == 0 && output.successful == total * 2 && sum == expected_sum * 2 && xor_value == 0 && elapsed > 0;
  output.message = output.valid ? "" : "queue/stack count or fingerprint validation failed";
  output.throughput = elapsed > 0 ? static_cast<double>(output.successful) / (static_cast<double>(elapsed) / 1'000'000'000.0) : 0.0;
  return output;
}

class MutexQueue {
 public:
  explicit MutexQueue(std::size_t capacity) : capacity_(capacity) {}
  bool push(Payload value) { std::unique_lock lock(mutex_); not_full_.wait(lock, [&] { return closed_ || values_.size() < capacity_; }); if (closed_) return false; values_.push(std::move(value)); lock.unlock(); not_empty_.notify_one(); return true; }
  std::optional<Payload> pop() { std::unique_lock lock(mutex_); not_empty_.wait(lock, [&] { return closed_ || !values_.empty(); }); if (values_.empty()) return std::nullopt; Payload value = std::move(values_.front()); values_.pop(); lock.unlock(); not_full_.notify_one(); return value; }
  void close() { std::lock_guard lock(mutex_); closed_ = true; not_empty_.notify_all(); not_full_.notify_all(); }
 private: std::size_t capacity_; std::mutex mutex_; std::condition_variable not_empty_, not_full_; std::queue<Payload> values_; bool closed_ = false;
};

class MutexStack {
 public:
  bool push(Payload value) { std::lock_guard lock(mutex_); if (closed_) return false; values_.push_back(std::move(value)); available_.notify_one(); return true; }
  std::optional<Payload> pop() { std::unique_lock lock(mutex_); available_.wait(lock, [&] { return closed_ || !values_.empty(); }); if (values_.empty()) return std::nullopt; Payload value = std::move(values_.back()); values_.pop_back(); return value; }
  void close() { std::lock_guard lock(mutex_); closed_ = true; available_.notify_all(); }
 private: std::mutex mutex_; std::condition_variable available_; std::vector<Payload> values_; bool closed_ = false;
};

template <class Map>
Result run_map(const Config& config, std::string implementation, std::string scenario, std::size_t workers, std::size_t repetition) {
  Map map(config.stripes);
  std::vector<WorkerResult> results(workers);
  std::barrier start(static_cast<std::ptrdiff_t>(workers + 1));
  std::vector<std::jthread> threads;
  const std::size_t key_space = config.high_contention ? 1 : std::max<std::size_t>(workers * 8, 8);
  for (std::size_t worker = 0; worker < workers; ++worker) threads.emplace_back([&, worker] {
    start.arrive_and_wait(); auto& result = results[worker];
    std::uint64_t state = config.seed + worker * 0x9e3779b97f4a7c15ULL + repetition;
    for (std::size_t op = 0; op < config.workload; ++op) {
      state = state * 6364136223846793005ULL + 1; const auto key = static_cast<std::size_t>(state % key_space);
      const bool read = (state % 100) < config.read_percent; const bool sampled = op % config.latency_period == worker % config.latency_period; const auto before = sampled ? Clock::now() : Clock::time_point{};
      if (read) { static_cast<void>(map.find(key)); } else { map.insert_or_assign(key, payload((worker << 32U) | op, config.element_size)); }
      if (sampled) result.samples_ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - before).count());
      ++result.successful;
    }
  });
  const auto begin = Clock::now(); start.arrive_and_wait(); for (auto& thread : threads) thread.join();
  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
  Result output{"map", std::move(implementation), std::move(scenario), workers, repetition}; output.elapsed_ns = elapsed;
  std::vector<std::uint64_t> samples; for (const auto& worker : results) { output.successful += worker.successful; output.failed += worker.failed; samples.insert(samples.end(), worker.samples_ns.begin(), worker.samples_ns.end()); }
  output.samples = samples.size(); output.p50 = percentile(samples, 50); output.p95 = percentile(samples, 95); output.p99 = percentile(samples, 99); output.maximum = samples.empty() ? 0 : *std::max_element(samples.begin(), samples.end());
  output.valid = output.successful == workers * config.workload && elapsed > 0; output.message = output.valid ? "" : "map operation validation failed"; output.throughput = elapsed > 0 ? static_cast<double>(output.successful) / (static_cast<double>(elapsed) / 1'000'000'000.0) : 0.0; return output;
}

class MutexMap {
 public:
  explicit MutexMap(std::size_t) {}
  std::optional<Payload> find(std::size_t key) { std::lock_guard lock(mutex_); const auto it = values_.find(key); return it == values_.end() ? std::nullopt : std::optional<Payload>{it->second}; }
  void insert_or_assign(std::size_t key, Payload value) { std::lock_guard lock(mutex_); values_.insert_or_assign(key, std::move(value)); }
 private: std::mutex mutex_; std::unordered_map<std::size_t, Payload> values_;
};

void add_for_workers(const Config& config, std::vector<Result>& results, std::string collection, std::string scenario, auto&& run) {
  std::vector<std::size_t> worker_counts{config.workers};
  if (scenario == "scalability") {
    worker_counts.clear();
    const std::size_t first_workers = collection == "map" ? 1 : 2;
    for (std::size_t workers = first_workers; workers < config.workers; workers *= 2) worker_counts.push_back(workers);
    if (worker_counts.empty() || worker_counts.back() != config.workers) worker_counts.push_back(config.workers);
  }
  for (const auto workers : worker_counts) for (std::size_t repeat = 0; repeat < config.warmup + config.repetitions; ++repeat) { auto result = run(workers, repeat); if (repeat >= config.warmup) results.push_back(std::move(result)); }
}

void run_selected(const Config& config, std::vector<Result>& results) {
  const auto wants = [&](Collection value) { return config.collection == Collection::all || config.collection == value; };
  const auto wants_impl = [&](Implementation value) { return config.implementation == Implementation::both || config.implementation == value; };
  const auto wants_scenario = [&](Scenario value) { return config.scenario == Scenario::all || config.scenario == value; };
  for (const auto scenario : {Scenario::throughput, Scenario::contention, Scenario::mixed, Scenario::scalability}) {
    if (!wants_scenario(scenario)) continue;
    const std::string name = scenario == Scenario::throughput ? "throughput" : scenario == Scenario::contention ? "contention" : scenario == Scenario::mixed ? "mixed" : "scalability";
    if (wants(Collection::queue) && scenario != Scenario::mixed) {
      if (wants_impl(Implementation::collection)) add_for_workers(config, results, "queue", name, [&](std::size_t workers, std::size_t repetition) { concurrent_collections::BlockingQueue<Payload> queue(config.capacity); return run_linear_collection(config, "queue", "collection", name, workers, [&](Payload value) { return queue.push(std::move(value)); }, [&] { return queue.pop(); }, [&] { queue.close(); }, repetition); });
      if (wants_impl(Implementation::baseline)) add_for_workers(config, results, "queue", name, [&](std::size_t workers, std::size_t repetition) { MutexQueue queue(config.capacity); return run_linear_collection(config, "queue", "baseline", name, workers, [&](Payload value) { return queue.push(std::move(value)); }, [&] { return queue.pop(); }, [&] { queue.close(); }, repetition); });
    }
    if (wants(Collection::stack) && scenario != Scenario::mixed) {
      if (wants_impl(Implementation::collection)) add_for_workers(config, results, "stack", name, [&](std::size_t workers, std::size_t repetition) { concurrent_collections::ThreadSafeStack<Payload> stack; return run_linear_collection(config, "stack", "collection", name, workers, [&](Payload value) { return stack.push(std::move(value)); }, [&] { return stack.pop(); }, [&] { stack.close(); }, repetition); });
      if (wants_impl(Implementation::baseline)) add_for_workers(config, results, "stack", name, [&](std::size_t workers, std::size_t repetition) { MutexStack stack; return run_linear_collection(config, "stack", "baseline", name, workers, [&](Payload value) { return stack.push(std::move(value)); }, [&] { return stack.pop(); }, [&] { stack.close(); }, repetition); });
    }
    if (wants(Collection::map) && (scenario == Scenario::mixed || scenario == Scenario::contention || scenario == Scenario::scalability)) {
      if (wants_impl(Implementation::collection)) add_for_workers(config, results, "map", name, [&](std::size_t workers, std::size_t repetition) { return run_map<concurrent_collections::ThreadSafeHashMap<std::size_t, Payload>>(config, "collection", name, workers, repetition); });
      if (wants_impl(Implementation::baseline)) add_for_workers(config, results, "map", name, [&](std::size_t workers, std::size_t repetition) { return run_map<MutexMap>(config, "baseline", name, workers, repetition); });
    }
  }
}

void write_csv(std::ostream& output, const Config& config, const std::vector<Result>& results) {
  output << "record_type,schema_version,collection,implementation,scenario,workers,workload_per_worker,capacity,stripes,read_percent,contention,element_size_bytes,warmup_repetitions,repetition_index,seed,latency_sampling_algorithm,latency_sample_period,elapsed_ns,successful_ops,failed_ops,throughput_ops_per_sec,latency_samples,latency_p50_ns,latency_p95_ns,latency_p99_ns,latency_max_ns,valid,validation_message,throughput_min_ops_per_sec,throughput_max_ops_per_sec,throughput_mean_ops_per_sec,throughput_median_ops_per_sec,throughput_stddev_ops_per_sec,throughput_cv_percent,scalability_speedup,scalability_efficiency\n";
  for (const auto& result : results) output << "repetition,1," << result.collection << ',' << result.implementation << ',' << result.scenario << ',' << result.workers << ',' << config.workload << ',' << (result.collection == "queue" ? std::to_string(config.capacity) : "") << ',' << (result.collection == "map" ? std::to_string(config.stripes) : "") << ',' << (result.collection == "map" ? std::to_string(config.read_percent) : "") << ',' << (config.high_contention ? "high" : "low") << ',' << config.element_size << ',' << config.warmup << ',' << result.repetition << ',' << config.seed << ",stride-v1," << config.latency_period << ',' << result.elapsed_ns << ',' << result.successful << ',' << result.failed << ',' << std::setprecision(17) << result.throughput << ',' << result.samples << ',' << result.p50 << ',' << result.p95 << ',' << result.p99 << ',' << result.maximum << ',' << (result.valid ? "true" : "false") << ',' << csv_quote(result.message) << ",,,,,,,,\n";
  for (const auto& aggregate : aggregate_results(results)) output << "aggregate,1," << aggregate.collection << ',' << aggregate.implementation << ',' << aggregate.scenario << ',' << aggregate.workers << ",,,,,,,,,,,,,,,,,,,,,," << aggregate.minimum << ',' << aggregate.maximum << ',' << aggregate.mean << ',' << aggregate.median << ',' << aggregate.stddev << ',' << aggregate.coefficient_of_variation << ',' << aggregate.speedup << ',' << aggregate.efficiency << '\n';
}

void write_json(std::ostream& output, const Config& config, const std::vector<Result>& results) {
  output << "{\n  \"schema_version\": 1,\n  \"run\": {\"latency_sampling_algorithm\": \"stride-v1\", \"hostname\": null, \"seed\": " << config.seed << ", \"workload_per_worker\": " << config.workload << "},\n  \"results\": [\n";
  for (std::size_t index = 0; index < results.size(); ++index) { const auto& result = results[index]; output << "    {\"collection\":\"" << result.collection << "\",\"implementation\":\"" << result.implementation << "\",\"scenario\":\"" << result.scenario << "\",\"workers\":" << result.workers << ",\"repetition\":" << result.repetition << ",\"elapsed_ns\":" << result.elapsed_ns << ",\"successful_ops\":" << result.successful << ",\"failed_ops\":" << result.failed << ",\"throughput_ops_per_sec\":" << std::setprecision(17) << result.throughput << ",\"latency\":{\"sample_count\":" << result.samples << ",\"p50_ns\":" << result.p50 << ",\"p95_ns\":" << result.p95 << ",\"p99_ns\":" << result.p99 << ",\"max_ns\":" << result.maximum << "},\"validation\":{\"passed\":" << (result.valid ? "true" : "false") << ",\"message\":\"" << json_escape(result.message) << "\"}}" << (index + 1 == results.size() ? "\n" : ",\n"); }
  output << "  ],\n  \"aggregates\": [\n";
  const auto aggregates = aggregate_results(results);
  for (std::size_t index = 0; index < aggregates.size(); ++index) { const auto& aggregate = aggregates[index]; output << "    {\"collection\":\"" << aggregate.collection << "\",\"implementation\":\"" << aggregate.implementation << "\",\"scenario\":\"" << aggregate.scenario << "\",\"workers\":" << aggregate.workers << ",\"throughput_min_ops_per_sec\":" << aggregate.minimum << ",\"throughput_max_ops_per_sec\":" << aggregate.maximum << ",\"throughput_mean_ops_per_sec\":" << aggregate.mean << ",\"throughput_median_ops_per_sec\":" << aggregate.median << ",\"throughput_stddev_ops_per_sec\":" << aggregate.stddev << ",\"throughput_cv_percent\":" << aggregate.coefficient_of_variation << ",\"scalability_speedup\":" << aggregate.speedup << ",\"scalability_efficiency\":" << aggregate.efficiency << "}" << (index + 1 == aggregates.size() ? "\n" : ",\n"); }
  output << "  ]\n}\n";
}

void emit(const Config& config, const std::vector<Result>& results) {
  const bool csv = config.format == Format::csv || config.format == Format::both; const bool json = config.format == Format::json || config.format == Format::both;
  if (!config.output) { if (csv) write_csv(std::cout, config, results); if (json) write_json(std::cout, config, results); return; }
  struct Artifact { std::filesystem::path target; std::filesystem::path temporary; };
  std::vector<Artifact> artifacts;
  const auto write_temporary = [&](const std::string& extension, auto&& writer) {
    const auto target = std::filesystem::path(config.output->string() + extension);
    const auto temporary = std::filesystem::path(target.string() + ".tmp");
    std::error_code error;
    if (std::filesystem::exists(target, error) || error) throw std::runtime_error("refusing to overwrite output file: " + target.string());
    {
      std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
      if (!stream) throw std::runtime_error("cannot open output file: " + temporary.string());
      writer(stream);
      stream.flush();
      if (!stream) throw std::runtime_error("cannot write output file: " + temporary.string());
    }
    artifacts.push_back({target, temporary});
  };
  try {
    if (csv) write_temporary(".csv", [&](auto& stream) { write_csv(stream, config, results); });
    if (json) write_temporary(".json", [&](auto& stream) { write_json(stream, config, results); });
    for (const auto& artifact : artifacts) {
      std::error_code error;
      std::filesystem::rename(artifact.temporary, artifact.target, error);
      if (error) throw std::runtime_error("cannot finalize output file: " + artifact.target.string());
    }
    const auto manifest = std::filesystem::path(config.output->string() + ".manifest.json");
    std::error_code manifest_error;
    if (std::filesystem::exists(manifest, manifest_error) || manifest_error) throw std::runtime_error("refusing to overwrite output manifest: " + manifest.string());
    const auto manifest_temporary = std::filesystem::path(manifest.string() + ".tmp");
    {
      std::ofstream stream(manifest_temporary, std::ios::binary | std::ios::trunc);
      if (!stream) throw std::runtime_error("cannot open output manifest: " + manifest_temporary.string());
      stream << "{\"schema_version\":1,\"complete\":true,\"artifacts\":[";
      for (std::size_t index = 0; index < artifacts.size(); ++index) stream << '"' << json_escape(artifacts[index].target.filename().string()) << '"' << (index + 1 == artifacts.size() ? "" : ",");
      stream << "]}\n";
      stream.flush();
      if (!stream) throw std::runtime_error("cannot write output manifest: " + manifest_temporary.string());
    }
    std::filesystem::rename(manifest_temporary, manifest, manifest_error);
    if (manifest_error) {
      std::filesystem::remove(manifest_temporary);
      throw std::runtime_error("cannot finalize output manifest: " + manifest.string());
    }
  } catch (...) {
    for (const auto& artifact : artifacts) {
      std::error_code ignored;
      std::filesystem::remove(artifact.temporary, ignored);
      std::filesystem::remove(artifact.target, ignored);
    }
    throw;
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const Config config = parse_args(argc, argv); std::vector<Result> results; run_selected(config, results);
    if (results.empty()) usage_error("the selected collection/scenario combination has no benchmark runs");
    emit(config, results); for (const auto& result : results) if (!result.valid) return 1; return 0;
  } catch (const std::invalid_argument& error) { std::cerr << "configuration error: " << error.what() << '\n'; return 2;
  } catch (const std::exception& error) { std::cerr << "benchmark error: " << error.what() << '\n'; return 3; }
}
