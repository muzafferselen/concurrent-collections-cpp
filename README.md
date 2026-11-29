# concurrent-collections-cpp

A header-only C++20 collection library with explicit, conventional locking semantics and no external dependencies.

## Collections

- `BlockingQueue<T>` is a bounded FIFO queue. `close()` wakes blocked producers and consumers, rejects future writes, and lets consumers drain queued values.
- `ThreadSafeStack<T>` is a closeable LIFO stack with blocking, non-blocking, and timed pop operations.
- `ThreadSafeHashMap<K, V>` shards entries across `shared_mutex`-protected stripes. Reads return copies; it never exposes references or iterators that could outlive a lock. `snapshot`, `size`, `clear`, and `reserve` visit stripes sequentially, so they are safe but are not atomic across the full map while other threads mutate it. `reserve(count)` distributes the requested total capacity across stripes with ceiling division, so physical reserved capacity can exceed `count`.

Collections are non-copyable and non-movable. They must outlive every thread that uses them. The library makes no lock-free claim. User types should preferably be nothrow movable and have non-throwing destructors. If construction or extraction throws after a blocking operation has been woken, the exception propagates, the collection remains valid, and another eligible waiter is notified so it can make progress. A throwing move during a pop may leave the retained extracted element moved-from. Custom `Hash`, `KeyEqual`, and stored types must be safe to invoke or copy concurrently; the standard defaults meet that expectation. Hash and equality objects must also remain stable and equivalent across the copies held by map stripes.

## Use

```cpp
#include <concurrent_collections/blocking_queue.hpp>
concurrent_collections::BlockingQueue<int> jobs{64};
jobs.push(42);
auto job = jobs.pop();
jobs.close();
```

## Build and test

```powershell
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
ctest --test-dir build --output-on-failure
```

The project requires CMake 3.20+ and a C++20 compiler. Repository targets build in standard C++ mode without compiler extensions. Tests use only the standard library and use joinable threads; no detached threads or external test framework are required. The installed-package consumer is also run through CTest against a staged prefix, supporting both single- and multi-config generators. Run only that check with `ctest --preset gcc-debug -L install`. Unit and staged-consumer tests are bounded by CTest timeouts; CI also has bounded test invocations and 15-minute job limits. CI covers GCC and Clang on Linux plus MSVC Debug and Release on Windows.

Strict warnings and sanitizer instrumentation apply only to repository-owned test targets; they are not exported to installed consumers. Address/undefined behavior sanitizers and ThreadSanitizer are mutually exclusive and require `BUILD_TESTING=ON` plus a GNU, Clang, or AppleClang compiler. For example:

```powershell
cmake -S . -B build-sanitized -DCONCURRENT_COLLECTIONS_ENABLE_SANITIZERS=ON
cmake --build build-sanitized
ctest --test-dir build-sanitized --output-on-failure
```

Local MinGW installations without sanitizer runtime libraries can configure this mode but may fail to link; Linux CI performs the instrumented build-and-test coverage.

## Local diagnostic benchmark

The optional benchmark has no dependencies and is disabled by default. Enable, build, and run it locally with:

```powershell
cmake -S . -B build-benchmark -DCONCURRENT_COLLECTIONS_BUILD_BENCHMARKS=ON
cmake --build build-benchmark --target concurrent-collections-benchmark
.\build-benchmark\benchmarks\concurrent-collections-benchmark.exe
```

It is not registered with CTest or run in CI. Its output is a local diagnostic only, not a portable performance claim or comparison.

## Install and consume

```powershell
cmake -S . -B build
cmake --install build --prefix install
```

Consumers can use `find_package(concurrent-collections-cpp CONFIG REQUIRED)` and link `concurrent-collections-cpp::concurrent-collections-cpp`. `find()` returns a copy and requires a copy-constructible mapped value; `snapshot()` additionally requires a copy-constructible key. `contains()` supports move-only mapped values.

See [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md), and [CHANGELOG.md](CHANGELOG.md).
