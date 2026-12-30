#pragma once
#include "money/money.hpp"
#include <cstdint>
#include <string>

namespace me {

using OrderId = uint64_t;

enum class Side { Buy, Sell };
enum class OrderType { Limit, Market };

struct Order {
    OrderId id = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    Price price{};          // limit price (ticks); ignored for market
    Quantity qty = Quantity(0);          // remaining qty
    Quantity original_qty = Quantity(0);
    uint64_t ts = 0;        // arrival sequence for time priority
    uint64_t account_id = 0;
};

struct Trade {
    OrderId buy_order_id = 0;
    OrderId sell_order_id = 0;
    Price price{};
    Quantity qty = Quantity(0);
    uint64_t ts = 0;
};

// Result type for operations
struct Error {
    std::string message;
};

} // namespace me
