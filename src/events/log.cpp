#include "events/log.hpp"
#include "matching/engine.hpp"
#include "events/event.hpp"

namespace me {

uint64_t EventLog::append(Event e) {
    if (e.seq == 0) e.seq = ++seq_counter_;
    else if (e.seq > seq_counter_) seq_counter_ = e.seq;
    events_.push_back(e);
    return e.seq;
}

OrderBook EventLog::replay() const {
    OrderBook book;
    for (const auto& e : events_) {
        switch (e.type) {
            case EventType::OrderAccepted: {
                const Order& o = std::get<OrderAcceptedPayload>(e.payload).order;
                if (book.has_order(o.id)) break;
                match_order(book, o);
                break;
            }
            case EventType::OrderCancelled: {
                OrderId id = std::get<OrderCancelledPayload>(e.payload).id;
                book.cancel_order(id);
                break;
            }
            case EventType::OrderReplaced: {
                const auto& p = std::get<OrderReplacedPayload>(e.payload);
                if (!book.has_order(p.old_id)) break;
                book.cancel_order(p.old_id);
                if (!book.has_order(p.new_order.id)) {
                    match_order(book, p.new_order);
                }
                break;
            }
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
