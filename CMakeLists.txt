cmake_minimum_required(VERSION 3.20)
project(concurrent-collections-cpp VERSION 0.1.0 LANGUAGES CXX)

add_library(concurrent-collections-cpp INTERFACE)
add_library(concurrent-collections-cpp::concurrent-collections-cpp ALIAS concurrent-collections-cpp)
target_include_directories(concurrent-collections-cpp INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(concurrent-collections-cpp INTERFACE cxx_std_20)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
