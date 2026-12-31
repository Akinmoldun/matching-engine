#pragma once
#include "book/order_book.hpp"
#include "events/log.hpp"
#include "order/order.hpp"
#include <string>
#include <vector>

namespace me {

// What to do when an incoming order would trade against a resting order
// with the same non-zero account_id. Default Allow keeps the old behavior.
enum class SelfTradePolicy { Allow, CancelResting, RejectIncoming };

// Matches an incoming order against the book. Returns trades.
// Limit orders rest if leftover qty; market orders cancel remainder.
// When policy is CancelResting, resting orders with the same non-zero
// account as the incoming order are cancelled (and their ids appended to
// *cancelled_self) instead of trading, but only the ones the incoming
// order actually reaches in price-time priority order.
std::vector<Trade> match_order(OrderBook& book, const Order& incoming,
                               SelfTradePolicy policy = SelfTradePolicy::Allow,
                               std::vector<OrderId>* cancelled_self = nullptr);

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

    void set_self_trade_policy(SelfTradePolicy policy) { self_trade_policy_ = policy; }
    SelfTradePolicy self_trade_policy() const { return self_trade_policy_; }

    // Replaces the event log with one OrderAccepted per resting order and
    // waiting stop order, in ts order. Replaying the compacted log gives the
    // same book. Older events are removed.
    void compact_log();

private:
    std::vector<Trade> execute(const Order& ord);
    // Triggers stops hit by these trades or by the current top of book
    // (cascading). Returns the trades caused by stops.
    std::vector<Trade> trigger_stops(const std::vector<Trade>& trades);
    bool crosses_self(const Order& ord) const;
    void cancel_self_resting(const Order& ord);

    OrderBook book_;
    EventLog log_;
    std::vector<Order> stop_orders_; // accepted, waiting for trigger
    SelfTradePolicy self_trade_policy_ = SelfTradePolicy::Allow;
};

} // namespace me
