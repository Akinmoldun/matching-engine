#include "book/order_book.hpp"
#include <algorithm>

namespace me {

bool OrderBook::add_order(const Order& o) {
    if (order_index.count(o.id)) return false;
    auto& side_map = (o.side == Side::Buy) ? bids : asks;
    auto it = side_map.find(o.price);
    if (it == side_map.end()) {
        PriceLevel lvl;
        lvl.price = o.price;
        lvl.orders.push_back(o);
        lvl.total_qty = Quantity(lvl.total_qty.value + o.qty.value);
        side_map[o.price] = std::move(lvl);
    } else {
        it->second.orders.push_back(o);
        it->second.total_qty = Quantity(it->second.total_qty.value + o.qty.value);
    }
    order_index[o.id] = Location{o.side, o.price};
    return true;
}

bool OrderBook::cancel_order(OrderId id) {
    auto li = order_index.find(id);
    if (li == order_index.end()) return false;
    Location loc = li->second;
    auto& side_map = (loc.side == Side::Buy) ? bids : asks;
    auto it = side_map.find(loc.price);
    if (it == side_map.end()) { order_index.erase(li); return false; }
    auto& lvl = it->second;
    auto oit = std::find_if(lvl.orders.begin(), lvl.orders.end(),
                            [id](const Order& o){ return o.id == id; });
    if (oit == lvl.orders.end()) { order_index.erase(li); return false; }
    lvl.total_qty = Quantity(lvl.total_qty.value - oit->qty.value);
    lvl.orders.erase(oit);
    if (lvl.orders.empty()) side_map.erase(it);
    order_index.erase(li);
    return true;
}

bool OrderBook::replace_order(OrderId id, Price new_price, Quantity new_qty, Order& out_new) {
    auto li = order_index.find(id);
    if (li == order_index.end()) return false;
    Location loc = li->second;
    auto& side_map = (loc.side == Side::Buy) ? bids : asks;
    auto it = side_map.find(loc.price);
    if (it == side_map.end()) return false;
    auto oit = std::find_if(it->second.orders.begin(), it->second.orders.end(),
                            [id](const Order& o){ return o.id == id; });
    if (oit == it->second.orders.end()) return false;
    Order old = *oit;
    // cancel old
    if (!cancel_order(id)) return false;
    // build new
    out_new = old;
    out_new.price = new_price;
    out_new.qty = new_qty;
    out_new.original_qty = new_qty;
    out_new.ts = next_ts();
    return add_order(out_new);
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids.empty()) return std::nullopt;
    return bids.rbegin()->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks.empty()) return std::nullopt;
    return asks.begin()->first;
}

std::optional<Price> OrderBook::spread() const {
    auto bb = best_bid();
    auto ba = best_ask();
    if (!bb || !ba) return std::nullopt;
    return Price(ba->value - bb->value);
}

bool OrderBook::has_order(OrderId id) const {
    return order_index.count(id) > 0;
}

std::optional<Order> OrderBook::find_order(OrderId id) const {
    auto li = order_index.find(id);
    if (li == order_index.end()) return std::nullopt;
    Location loc = li->second;
    const auto& side_map = (loc.side == Side::Buy) ? bids : asks;
    auto it = side_map.find(loc.price);
    if (it == side_map.end()) return std::nullopt;
    for (const auto& o : it->second.orders)
        if (o.id == id) return o;
    return std::nullopt;
}

void OrderBook::clear() {
    bids.clear();
    asks.clear();
    order_index.clear();
    seq_counter = 0;
}

uint64_t OrderBook::next_ts() { return ++seq_counter; }

} // namespace me
