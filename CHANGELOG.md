# Changelog

## Unreleased

- Added installable CMake package exports and staged-install consumer verification through CTest, including single- and multi-config generators.
- Added GCC/Clang Debug and Release CI coverage plus MSVC Debug and Release CI coverage.
- Added move-only-safe `ThreadSafeHashMap::contains`.
- Added queue producer and queue/stack consumer exception-progress fixes: a throwing woken operation now notifies another eligible waiter.
- Added move-only queue/stack extraction coverage and coordinated regressions for exception-path waiter progress.
- Added sanitizer configuration (local MinGW validation requires sanitizer runtime libraries).
- Scoped strict warnings and sanitizer instrumentation to repository test targets, preserving a clean installed consumer interface; repository targets now disable compiler extensions.
- Added bounded CTest execution and CI job limits without changing the Debug/Release matrix or staged package-consumer flow.
- Replaced the opt-in dependency-free local benchmark with a configurable queue/stack/map framework, semantically equivalent single-mutex baselines, synchronized worker startup, deterministic workload sampling, and CSV/JSON diagnostic output; it remains excluded from CTest and CI.
- Added `ThreadSafeLinkedList`, an unbounded coarse-lock FIFO collection with close-and-drain behavior, move-only extraction support, snapshot copies, deterministic concurrency tests, stress coverage, and installed-package validation.
