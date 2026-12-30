#pragma once
#include "book/order_book.hpp"
#include "events/log.hpp"
#include "order/order.hpp"
#include <string>
#include <vector>

namespace me {

// Matches an incoming order against the book. Returns trades.
// Limit orders rest if leftover qty; market orders cancel remainder.
std::vector<Trade> match_order(OrderBook& book, const Order& incoming);

// Validation
bool valid_order(const Order& o, std::string& reason);

// High-level engine: validates, matches, logs events, manages lifecycle.
// Each Engine owns one instrument. Use ShardedEngine for many instruments.
class Engine {
public:
    Engine() = default;

    struct ProcessResult {
        bool accepted = false;
        std::string reject_reason;
        std::vector<Trade> trades;
    };

    ProcessResult process(const Order& incoming);
    bool cancel(OrderId id);
    bool replace(OrderId id, Price new_price, Quantity new_qty);

    OrderBook& book() { return book_; }
    const OrderBook& book() const { return book_; }
    EventLog& log() { return log_; }
    const EventLog& log() const { return log_; }

    // True for resting limit orders and untriggered stop orders.
    bool has_order(OrderId id) const;
    size_t stop_order_count() const { return stop_orders_.size(); }

private:
    std::vector<Trade> execute(const Order& ord);
    // Triggers stops hit by these trades (cascading). Returns the trades caused by stops.
    std::vector<Trade> trigger_stops(const std::vector<Trade>& trades);

    OrderBook book_;
    EventLog log_;
    std::vector<Order> stop_orders_; // accepted, waiting for trigger
};

} // namespace me
