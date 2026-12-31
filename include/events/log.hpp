#pragma once
#include "events/event.hpp"
#include "book/order_book.hpp"
#include <vector>

namespace me {

class EventLog {
public:
    uint64_t append(Event e);
    const std::vector<Event>& events() const { return events_; }
    size_t size() const { return events_.size(); }
    void clear() { events_.clear(); seq_counter_ = 0; }

    // Replaces the log with one OrderAccepted per resting book order and per
    // waiting stop order, in ts order. Replay then rebuilds the same book.
    void compact(const OrderBook& book, const std::vector<Order>& stops = {});

    // Rebuild book state from events (no re-logging).
    OrderBook replay() const;

    std::vector<uint8_t> serialize() const;
    static EventLog deserialize(const std::vector<uint8_t>& data);
    void load(const std::vector<Event>& evs);

private:
    std::vector<Event> events_;
    uint64_t seq_counter_ = 0;
};

} // namespace me
