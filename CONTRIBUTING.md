# Contributing

Use CMake 3.20+ and a C++20 compiler. Configure, build, and test with `cmake --preset gcc-debug`, `cmake --build --preset gcc-debug`, and `ctest --preset gcc-debug`. The `installed-package-consumer` CTest label verifies a clean staged installation; run it with `ctest --preset gcc-debug -L install`. Keep concurrency tests deterministic: coordinate threads explicitly and do not use sleeps to establish correctness.
