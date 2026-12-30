#pragma once
#include "order/order.hpp"
#include <condition_variable>
#include <mutex>
#include <queue>

namespace me {

class ThreadSafeQueue {
public:
    void push(const Order& o);
    bool try_pop(Order& out);
    void wait_and_pop(Order& out);
    size_t size() const;
    void shutdown();
    bool is_shutdown() const;
private:
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::queue<Order> q_;
    bool shutdown_ = false;
};

} // namespace me
