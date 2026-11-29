cmake_minimum_required(VERSION 3.20)
project(concurrent-collections-consumer LANGUAGES CXX)

find_package(concurrent-collections-cpp CONFIG REQUIRED)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE concurrent-collections-cpp::concurrent-collections-cpp)

include(CTest)
add_test(NAME consumer COMMAND consumer)
set_tests_properties(consumer PROPERTIES TIMEOUT 30)
