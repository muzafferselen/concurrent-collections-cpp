#include <exception>
#include <iostream>

void run_blocking_queue_tests();
void run_thread_safe_stack_tests();
void run_thread_safe_hash_map_tests();
void run_thread_safe_linked_list_tests();
void run_blocking_queue_stress_tests();
void run_thread_safe_stack_stress_tests();
void run_thread_safe_hash_map_stress_tests();
void run_thread_safe_linked_list_stress_tests();

int main() {
  try {
    run_blocking_queue_tests();
    run_thread_safe_stack_tests();
    run_thread_safe_hash_map_tests();
    run_thread_safe_linked_list_tests();
    run_blocking_queue_stress_tests();
    run_thread_safe_stack_stress_tests();
    run_thread_safe_hash_map_stress_tests();
    run_thread_safe_linked_list_stress_tests();
    std::cout << "All tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "Test failure: " << error.what() << '\n';
    return 1;
  }
}
