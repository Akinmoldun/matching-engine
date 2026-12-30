#include "gateway/queue.hpp"

namespace me {

void ThreadSafeQueue::push(const Order& o) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        q_.push(o);
    }
    cv_.notify_one();
}

bool ThreadSafeQueue::try_pop(Order& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (q_.empty()) return false;
    out = q_.front(); q_.pop();
    return true;
}

void ThreadSafeQueue::wait_and_pop(Order& out) {
    std::unique_lock<std::mutex> lk(mtx_);
    cv_.wait(lk, [this]{ return shutdown_ || !q_.empty(); });
    if (q_.empty()) return;
    out = q_.front(); q_.pop();
}

size_t ThreadSafeQueue::size() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return q_.size();
}

void ThreadSafeQueue::shutdown() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        shutdown_ = true;
    }
    cv_.notify_all();
}

bool ThreadSafeQueue::is_shutdown() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return shutdown_;
}

} // namespace me
