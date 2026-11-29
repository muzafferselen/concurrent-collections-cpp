function(configure_repository_test_target target)
  target_link_libraries(${target} PRIVATE concurrent-collections-cpp)
  target_compile_features(${target} PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  elseif(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX)
  endif()
  if(CONCURRENT_COLLECTIONS_ENABLE_SANITIZERS)
    target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  elseif(CONCURRENT_COLLECTIONS_ENABLE_THREAD_SANITIZER)
    target_compile_options(${target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
  endif()
endfunction()

add_executable(concurrent-collections-tests
  test_main.cpp
  blocking_queue_tests.cpp
  thread_safe_stack_tests.cpp
  thread_safe_hash_map_tests.cpp
  thread_safe_linked_list_tests.cpp
  stress/blocking_queue_stress_tests.cpp
  stress/thread_safe_stack_stress_tests.cpp
  stress/thread_safe_hash_map_stress_tests.cpp
  stress/thread_safe_linked_list_stress_tests.cpp)
configure_repository_test_target(concurrent-collections-tests)
target_include_directories(concurrent-collections-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if(CONCURRENT_COLLECTIONS_TEST_NO_ELIDE)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(concurrent-collections-tests PRIVATE -fno-elide-constructors)
  else()
    message(FATAL_ERROR "CONCURRENT_COLLECTIONS_TEST_NO_ELIDE requires a GNU, Clang, or AppleClang compiler")
  endif()
endif()
if(CONCURRENT_COLLECTIONS_ENABLE_SANITIZERS)
  target_link_options(concurrent-collections-tests PRIVATE -fsanitize=address,undefined)
elseif(CONCURRENT_COLLECTIONS_ENABLE_THREAD_SANITIZER)
  target_link_options(concurrent-collections-tests PRIVATE -fsanitize=thread)
endif()
add_test(NAME concurrent-collections-tests COMMAND concurrent-collections-tests)
set_tests_properties(concurrent-collections-tests PROPERTIES TIMEOUT 60)

function(add_header_compilation_check target source)
  add_library(${target} OBJECT ${source})
  configure_repository_test_target(${target})
endfunction()

add_header_compilation_check(header-compilation-blocking-queue header_compilation/blocking_queue.cpp)
add_header_compilation_check(header-compilation-thread-safe-stack header_compilation/thread_safe_stack.cpp)
add_header_compilation_check(header-compilation-thread-safe-hash-map header_compilation/thread_safe_hash_map.cpp)
add_header_compilation_check(header-compilation-thread-safe-linked-list header_compilation/thread_safe_linked_list.cpp)

set(PACKAGE_TEST_STAGE "${CMAKE_CURRENT_BINARY_DIR}/package-stage")
set(PACKAGE_TEST_MULTI_CONFIG FALSE)
set(PACKAGE_TEST_GENERATOR_PLATFORM "")
set(PACKAGE_TEST_GENERATOR_TOOLSET "")
set(PACKAGE_TEST_CXX_COMPILER "")

if(CMAKE_CONFIGURATION_TYPES)
  set(PACKAGE_TEST_MULTI_CONFIG TRUE)
endif()

if(CMAKE_GENERATOR MATCHES "Visual Studio")
  set(PACKAGE_TEST_GENERATOR_PLATFORM "${CMAKE_GENERATOR_PLATFORM}")
  set(PACKAGE_TEST_GENERATOR_TOOLSET "${CMAKE_GENERATOR_TOOLSET}")
elseif(NOT CMAKE_GENERATOR MATCHES "Xcode")
  set(PACKAGE_TEST_CXX_COMPILER "${CMAKE_CXX_COMPILER}")
endif()

configure_file(package_consumer_test.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/package_consumer_test.cmake" @ONLY)
if(CMAKE_CONFIGURATION_TYPES)
  add_test(
    NAME installed-package-consumer
    COMMAND "${CMAKE_COMMAND}" "-Dpackage_test_config=$<CONFIG>" -P
            "${CMAKE_CURRENT_BINARY_DIR}/package_consumer_test.cmake")
else()
  add_test(
    NAME installed-package-consumer
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_BINARY_DIR}/package_consumer_test.cmake")
endif()

set_tests_properties(installed-package-consumer PROPERTIES LABELS "install;consumer" TIMEOUT 60)
