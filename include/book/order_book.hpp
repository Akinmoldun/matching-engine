#pragma once
#include "book/price_level.hpp"
#include "order/order.hpp"
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace me {

struct Location {
    Side side = Side::Buy;
    Price price{};
};

class OrderBook {
public:
    std::map<Price, PriceLevel> bids; // ascending; best bid = rbegin
    std::map<Price, PriceLevel> asks; // ascending; best ask = begin
    std::unordered_map<OrderId, Location> order_index;

    bool add_order(const Order& o);          // false if duplicate id
    bool cancel_order(OrderId id);           // false if unknown
    // replace: returns false if unknown/invalid
    bool replace_order(OrderId id, Price new_price, Quantity new_qty, Order& out_new);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    std::optional<Price> spread() const;

    // helpers
    bool has_order(OrderId id) const;
    std::optional<Order> find_order(OrderId id) const;

    // for clearing / replay
    void clear();

    uint64_t seq_counter = 0; // arrival sequence generator
    uint64_t next_ts();
};

} // namespace me
