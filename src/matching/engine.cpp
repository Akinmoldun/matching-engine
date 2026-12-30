#include "matching/engine.hpp"
#include <algorithm>
#include <iterator>

namespace me {

bool valid_order(const Order& o, std::string& reason) {
    if (o.qty.value <= 0) { reason = "zero or negative quantity"; return false; }
    if (o.type == OrderType::Limit && o.price.value < 0) { reason = "negative price"; return false; }
    if (o.id == 0) { reason = "invalid order id"; return false; }
    return true;
}

std::vector<Trade> match_order(OrderBook& book, const Order& incoming) {
    std::vector<Trade> trades;
    Order inc = incoming;
    const bool is_buy = inc.side == Side::Buy;
    auto& opposite = is_buy ? book.asks : book.bids;

    while (inc.qty.value > 0 && !opposite.empty()) {
        auto it = is_buy ? opposite.begin() : std::prev(opposite.end());
        const Price best = it->first;
        if (inc.type == OrderType::Limit &&
            (is_buy ? best.value > inc.price.value : best.value < inc.price.value)) {
            break;
        }
        auto& lvl = it->second;
        while (inc.qty.value > 0 && !lvl.orders.empty()) {
            Order& resting = lvl.orders.front();
            int64_t q = std::min(inc.qty.value, resting.qty.value);
            Trade t;
            t.buy_order_id = is_buy ? inc.id : resting.id;
            t.sell_order_id = is_buy ? resting.id : inc.id;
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
        if (lvl.orders.empty()) opposite.erase(it);
    }

    if (inc.qty.value > 0 && inc.type == OrderType::Limit) {
        book.add_order(inc);
    }
    // market remainder is cancelled (no rest)
    return trades;
}

Engine::ProcessResult Engine::process(const Order& incoming) {
    ProcessResult res;
    auto reject = [&](const std::string& reason) {
        res.reject_reason = reason;
        Event ev;
        ev.ts = incoming.ts;
        ev.type = EventType::OrderRejected;
        OrderRejectedPayload p;
        p.id = incoming.id;
        p.reason = reason;
        ev.payload = p;
        log_.append(ev);
        return res;
    };

    if (book_.has_order(incoming.id)) return reject("duplicate order id");

    Order ord = incoming;
    ord.original_qty = ord.qty;
    std::string reason;
    if (!valid_order(ord, reason)) return reject(reason);

    if (ord.ts == 0) ord.ts = book_.next_ts();
    else book_.seq_counter = std::max(book_.seq_counter, ord.ts);

    Event acc;
    acc.ts = ord.ts;
    acc.type = EventType::OrderAccepted;
    OrderAcceptedPayload ap;
    ap.order = ord;
    acc.payload = ap;
    log_.append(acc);

    auto trades = match_order(book_, ord);
    for (const auto& t : trades) {
        Event te;
        te.ts = t.ts;
        te.type = EventType::TradeExecuted;
        TradePayload tp;
        tp.trade = t;
        te.payload = tp;
        log_.append(te);
    }

    if (ord.type == OrderType::Market) {
        int64_t filled = 0;
        for (const auto& t : trades) filled += t.qty.value;
        if (filled < ord.qty.value) {
            Event ce;
            ce.ts = ord.ts;
            ce.type = EventType::OrderCancelled;
            OrderCancelledPayload cp;
            cp.id = ord.id;
            ce.payload = cp;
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
    Event ev;
    ev.type = EventType::OrderCancelled;
    OrderCancelledPayload p;
    p.id = id;
    ev.payload = p;
    log_.append(ev);
    return true;
}

bool Engine::replace(OrderId id, Price new_price, Quantity new_qty) {
    if (new_qty.value <= 0) return false;
    if (new_price.value < 0) return false;
    auto old = book_.find_order(id);
    if (!old) return false;
    book_.cancel_order(id);

    Order newo = *old;
    newo.price = new_price;
    newo.qty = new_qty;
    newo.original_qty = new_qty;
    newo.ts = book_.next_ts();

    Event ce;
    ce.type = EventType::OrderCancelled;
    OrderCancelledPayload cp;
    cp.id = id;
    ce.payload = cp;
    log_.append(ce);

    Event ae;
    ae.type = EventType::OrderAccepted;
    OrderAcceptedPayload ap;
    ap.order = newo;
    ae.payload = ap;
    log_.append(ae);

    auto trades = match_order(book_, newo);
    for (const auto& t : trades) {
        Event te;
        te.type = EventType::TradeExecuted;
        TradePayload tp;
        tp.trade = t;
        te.payload = tp;
        log_.append(te);
    }

    Event re;
    re.type = EventType::OrderReplaced;
    OrderReplacedPayload rp;
    rp.old_id = id;
    rp.new_order = newo;
    re.payload = rp;
    log_.append(re);
    return true;
}

} // namespace me
