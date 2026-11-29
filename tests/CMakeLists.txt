add_executable(concurrent-collections-tests test_main.cpp)
target_link_libraries(concurrent-collections-tests PRIVATE concurrent-collections-cpp)
target_compile_features(concurrent-collections-tests PRIVATE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(concurrent-collections-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
elseif(MSVC)
  target_compile_options(concurrent-collections-tests PRIVATE /W4 /WX)
endif()
if(CONCURRENT_COLLECTIONS_ENABLE_SANITIZERS)
  target_compile_options(concurrent-collections-tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(concurrent-collections-tests PRIVATE -fsanitize=address,undefined)
elseif(CONCURRENT_COLLECTIONS_ENABLE_THREAD_SANITIZER)
  target_compile_options(concurrent-collections-tests PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
  target_link_options(concurrent-collections-tests PRIVATE -fsanitize=thread)
endif()
add_test(NAME concurrent-collections-tests COMMAND concurrent-collections-tests)
set_tests_properties(concurrent-collections-tests PROPERTIES TIMEOUT 60)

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
