#include "matching/engine.hpp"
#include <algorithm>

namespace me {

bool valid_order(const Order& o, std::string& reason) {
    if (o.qty.value <= 0) { reason = "zero or negative quantity"; return false; }
    if (o.original_qty.value <= 0) { reason = "zero or negative quantity"; return false; }
    if (o.type == OrderType::Limit) {
        if (o.price.value < 0) { reason = "negative price"; return false; }
    }
    if (o.id == 0) { reason = "invalid order id"; return false; }
    return true;
}

std::vector<Trade> match_order(OrderBook& book, const Order& incoming) {
    std::vector<Trade> trades;
    Order inc = incoming;

    if (inc.side == Side::Buy) {
        while (inc.qty.value > 0) {
            auto ba = book.best_ask();
            if (!ba) break;
            if (inc.type == OrderType::Limit && ba->value > inc.price.value) break;
            auto it = book.asks.find(*ba);
            if (it == book.asks.end()) break;
            auto& lvl = it->second;
            while (inc.qty.value > 0 && !lvl.orders.empty()) {
                Order& resting = lvl.orders.front();
                int64_t q = std::min(inc.qty.value, resting.qty.value);
                Trade t;
                t.buy_order_id = inc.id;
                t.sell_order_id = resting.id;
                t.price = resting.price;
                t.qty = Quantity(q);
                t.ts = inc.ts;
                trades.push_back(t);
                inc.qty = Quantity(inc.qty.value - q);
                resting.qty = Quantity(resting.qty.value - q);
                lvl.total_qty = Quantity(lvl.total_qty.value - q);
                if (resting.qty.value == 0) {
                    book.order_index.erase(resting.id);
                    lvl.orders.pop_front();
                }
            }
            if (lvl.orders.empty()) book.asks.erase(it);
        }
    } else {
        while (inc.qty.value > 0) {
            auto bb = book.best_bid();
            if (!bb) break;
            if (inc.type == OrderType::Limit && bb->value < inc.price.value) break;
            auto it = book.bids.find(*bb);
            if (it == book.bids.end()) break;
            auto& lvl = it->second;
            while (inc.qty.value > 0 && !lvl.orders.empty()) {
                Order& resting = lvl.orders.front();
                int64_t q = std::min(inc.qty.value, resting.qty.value);
                Trade t;
                t.buy_order_id = resting.id;
                t.sell_order_id = inc.id;
                t.price = resting.price;
                t.qty = Quantity(q);
                t.ts = inc.ts;
                trades.push_back(t);
                inc.qty = Quantity(inc.qty.value - q);
                resting.qty = Quantity(resting.qty.value - q);
                lvl.total_qty = Quantity(lvl.total_qty.value - q);
                if (resting.qty.value == 0) {
                    book.order_index.erase(resting.id);
                    lvl.orders.pop_front();
                }
            }
            if (lvl.orders.empty()) book.bids.erase(it);
        }
    }

    if (inc.qty.value > 0 && inc.type == OrderType::Limit) {
        inc.original_qty = incoming.original_qty;
        book.add_order(inc);
    }
    // market remainder cancelled (no rest)
    return trades;
}

Engine::ProcessResult Engine::process(const Order& incoming) {
    ProcessResult res;
    // duplicate id check
    if (book_.has_order(incoming.id)) {
        res.reject_reason = "duplicate order id";
        Event ev; ev.ts = incoming.ts; ev.type = EventType::OrderRejected;
        OrderRejectedPayload p; p.id = incoming.id; p.reason = res.reject_reason; ev.payload = p;
        log_.append(ev);
        return res;
    }
    std::string reason;
    if (!valid_order(incoming, reason)) {
        res.reject_reason = reason;
        Event ev; ev.ts = incoming.ts; ev.type = EventType::OrderRejected;
        OrderRejectedPayload p; p.id = incoming.id; p.reason = reason; ev.payload = p;
        log_.append(ev);
        return res;
    }
    // assign ts if zero
    Order ord = incoming;
    if (ord.ts == 0) ord.ts = book_.next_ts();
    else book_.seq_counter = std::max(book_.seq_counter, ord.ts);
    // Actually ensure seq_counter tracks
    // set original_qty if zero
    if (ord.original_qty.value == 0) ord.original_qty = ord.qty;

    // accepted event
    Event acc; acc.ts = ord.ts; acc.type = EventType::OrderAccepted;
    OrderAcceptedPayload ap; ap.order = ord; acc.payload = ap;
    log_.append(acc);

    auto trades = match_order(book_, ord);
    for (const auto& t : trades) {
        Event te; te.ts = t.ts; te.type = EventType::TradeExecuted;
        TradePayload tp; tp.trade = t; te.payload = tp;
        log_.append(te);
    }
    // if market order with remainder cancelled, emit cancelled? only if not fully filled and not rested
    // Determine if remainder cancelled: if incoming market and leftover. We can check if ord not in book and qty leftover.
    // Simpler: if market type and there was leftover, emit OrderCancelled for the original order id.
    // We'll detect: if ord.type==Market and after matching, order not in book (remainder not rested) and trades didn't consume all.
    // Compute consumed
    int64_t consumed = 0;
    for (const auto& t : trades) consumed += t.qty.value;
    if (ord.type == OrderType::Market && consumed < ord.original_qty.value && consumed < ord.original_qty.value) {
        // remainder cancelled
        int64_t rem = ord.original_qty.value - consumed;
        if (rem > 0) {
            Event ce; ce.ts = ord.ts; ce.type = EventType::OrderCancelled;
            OrderCancelledPayload cp; cp.id = ord.id; ce.payload = cp;
            log_.append(ce);
        }
    }
    res.accepted = true;
    res.trades = trades;
    return res;
}

bool Engine::cancel(OrderId id) {
    if (!book_.has_order(id)) return false;
    if (!book_.cancel_order(id)) return false;
    Event ev; ev.type = EventType::OrderCancelled;
    OrderCancelledPayload p; p.id = id; ev.payload = p;
    log_.append(ev);
    return true;
}

bool Engine::replace(OrderId id, Price new_price, Quantity new_qty) {
    if (new_qty.value <= 0) return false;
    if (new_price.value < 0) return false;
    if (!book_.has_order(id)) return false;
    Order newo;
    if (!book_.replace_order(id, new_price, new_qty, newo)) return false;
    // emit cancelled old + accepted new + maybe trades? replace as cancel+new incoming should match.
    // We already removed old and added new via replace_order (add only, no match). Need match new order.
    // Actually replace should treat new order as incoming: match then rest.
    // Remove the just-added resting order and run match_order instead.
    book_.cancel_order(newo.id); // remove placeholder
    // re-add via match_order (which rests if leftover)
    auto trades = match_order(book_, newo);
    Event ce; ce.type = EventType::OrderCancelled; OrderCancelledPayload cp; cp.id = id; ce.payload = cp; log_.append(ce);
    Event ae; ae.type = EventType::OrderAccepted; OrderAcceptedPayload ap; ap.order = newo; ae.payload = ap; log_.append(ae);
    for (const auto& t : trades) {
        Event te; te.type = EventType::TradeExecuted; TradePayload tp; tp.trade = t; te.payload = tp; log_.append(te);
    }
    Event re; re.type = EventType::OrderReplaced; OrderReplacedPayload rp; rp.old_id = id; rp.new_order = newo; re.payload = rp; log_.append(re);
    return true;
}

} // namespace me
