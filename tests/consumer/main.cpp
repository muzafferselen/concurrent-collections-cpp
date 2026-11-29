#include <concurrent_collections/blocking_queue.hpp>
#include <concurrent_collections/thread_safe_hash_map.hpp>
#include <concurrent_collections/thread_safe_linked_list.hpp>
#include <concurrent_collections/thread_safe_stack.hpp>

#include <thread>

int main() {
  concurrent_collections::BlockingQueue<int> queue(1);
  concurrent_collections::ThreadSafeStack<int> stack;
  concurrent_collections::ThreadSafeHashMap<int, int> map;
  concurrent_collections::ThreadSafeLinkedList<int> list;
  std::thread producer([&queue] { (void)queue.push(1); });
  producer.join();
  const auto value = queue.pop();
  return value && *value == 1 && stack.push(2) && map.insert(3, 4) && map.contains(3) && list.push_back(5) &&
                 list.pop_front() == 5
             ? 0
             : 1;
}
