#pragma once
#include "order/order.hpp"
#include <deque>

namespace me {

struct PriceLevel {
    Price price{};
    std::deque<Order> orders;
    Quantity total_qty = Quantity(0);
};

} // namespace me
