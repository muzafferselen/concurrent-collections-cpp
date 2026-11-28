# concurrent-collections-cpp

A header-only C++20 collection library with explicit, conventional locking semantics and no external dependencies.

## Collections

- `BlockingQueue<T>` is a bounded FIFO queue. `close()` wakes blocked producers and consumers, rejects future writes, and lets consumers drain queued values.
- `ThreadSafeStack<T>` is a closeable LIFO stack with blocking, non-blocking, and timed pop operations.
- `ThreadSafeHashMap<K, V>` shards entries across `shared_mutex`-protected stripes. Reads return copies; it never exposes references or iterators that could outlive a lock. `snapshot`, `size`, `clear`, and `reserve` visit stripes sequentially, so they are safe but are not atomic across the full map while other threads mutate it.

Collections are non-copyable and non-movable. They must outlive every thread that uses them. The library makes no lock-free claim. User types should preferably be nothrow movable; a throwing move during a pop leaves the collection valid but may leave its extracted element moved-from. Custom `Hash`, `KeyEqual`, and stored types must be safe to invoke or copy concurrently; the standard defaults meet that expectation.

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

The project requires CMake 3.20+ and a C++20 compiler. Tests use only the standard library and use joinable threads; no detached threads or external test framework are required.
