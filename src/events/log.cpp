#include "events/log.hpp"
#include "matching/engine.hpp"
#include "events/event.hpp"
#include <algorithm>

namespace me {

uint64_t EventLog::append(Event e) {
    if (e.seq == 0) e.seq = ++seq_counter_;
    else if (e.seq > seq_counter_) seq_counter_ = e.seq;
    events_.push_back(e);
    return e.seq;
}

void EventLog::compact(const OrderBook& book, const std::vector<Order>& stops) {
    std::vector<const Order*> keep;
    for (const auto& entry : book.bids)
        for (const auto& o : entry.second.orders) keep.push_back(&o);
    for (const auto& entry : book.asks)
        for (const auto& o : entry.second.orders) keep.push_back(&o);
    for (const auto& o : stops) keep.push_back(&o);
    std::sort(keep.begin(), keep.end(),
              [](const Order* a, const Order* b) { return a->ts < b->ts; });

    events_.clear();
    seq_counter_ = 0;
    for (const Order* o : keep) {
        Event e;
        e.ts = o->ts;
        e.type = EventType::OrderAccepted;
        OrderAcceptedPayload p;
        p.order = *o;
        e.payload = p;
        append(e);
    }
}

OrderBook EventLog::replay() const {
    OrderBook book;
    for (const auto& e : events_) {
        switch (e.type) {
            case EventType::OrderAccepted: {
                const Order& o = std::get<OrderAcceptedPayload>(e.payload).order;
                if (o.type == OrderType::Stop || o.type == OrderType::StopLimit) break;
                if (book.has_order(o.id)) break;
                match_order(book, o);
                break;
            }
            case EventType::StopTriggered: {
                const Order& o = std::get<StopTriggeredPayload>(e.payload).order;
                match_order(book, o);
                break;
            }
            case EventType::OrderCancelled: {
                OrderId id = std::get<OrderCancelledPayload>(e.payload).id;
                book.cancel_order(id);
                break;
            }
            case EventType::OrderReplaced:
                // Replay of the preceding cancel + accept events already applied this change.
                break;
            default: break;
        }
    }
    return book;
}

std::vector<uint8_t> EventLog::serialize() const {
    return serialize_events(events_);
}

EventLog EventLog::deserialize(const std::vector<uint8_t>& data) {
    EventLog log;
    auto evs = deserialize_events(data);
    log.load(evs);
    return log;
}

void EventLog::load(const std::vector<Event>& evs) {
    events_ = evs;
    seq_counter_ = 0;
    for (const auto& e : events_) if (e.seq > seq_counter_) seq_counter_ = e.seq;
}

} // namespace me
