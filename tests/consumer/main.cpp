#include <concurrent_collections/blocking_queue.hpp>
#include <concurrent_collections/thread_safe_hash_map.hpp>
#include <concurrent_collections/thread_safe_stack.hpp>

int main() {
  concurrent_collections::BlockingQueue<int> queue(1);
  concurrent_collections::ThreadSafeStack<int> stack;
  concurrent_collections::ThreadSafeHashMap<int, int> map;
  return queue.push(1) && stack.push(2) && map.insert(3, 4) && map.contains(3) ? 0 : 1;
}
