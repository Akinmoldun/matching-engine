#include "matching/engine.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>

namespace me {

namespace {
bool is_stop(OrderType t) { return t == OrderType::Stop || t == OrderType::StopLimit; }
} // namespace

bool valid_order(const Order& o, std::string& reason) {
    if (o.qty.value <= 0) { reason = "zero or negative quantity"; return false; }
    if (o.type == OrderType::Limit && o.price.value < 0) { reason = "negative price"; return false; }
    if (o.type == OrderType::StopLimit && o.price.value < 0) { reason = "negative price"; return false; }
    if (is_stop(o.type) && o.stop_price.value <= 0) { reason = "zero or negative stop price"; return false; }
    if (o.id == 0) { reason = "invalid order id"; return false; }
    return true;
}

std::vector<Trade> match_order(OrderBook& book, const Order& incoming,
                               SelfTradePolicy policy, std::vector<OrderId>* cancelled_self) {
    std::vector<Trade> trades;
    Order inc = incoming;
    const bool is_buy = inc.side == Side::Buy;
    auto& opposite = is_buy ? book.asks : book.bids;

    while (inc.qty.value > 0 && !opposite.empty()) {
        auto it = is_buy ? opposite.begin() : std::prev(opposite.end());
        const Price best = it->first;
        if ((inc.type == OrderType::Limit || inc.type == OrderType::StopLimit) &&
            (is_buy ? best.value > inc.price.value : best.value < inc.price.value)) {
            break;
        }
        auto& lvl = it->second;
        bool level_erased = false;
        while (inc.qty.value > 0 && !lvl.orders.empty() && !level_erased) {
            Order& resting = lvl.orders.front();
            // Self-trade prevention (CancelResting): when the incoming order
            // reaches a resting order with the same non-zero account, cancel
            // that resting order instead of trading. Only orders actually
            // reached (in price-time priority) are cancelled.
            if (policy == SelfTradePolicy::CancelResting && inc.account_id != 0 &&
                resting.account_id == inc.account_id) {
                if (cancelled_self) cancelled_self->push_back(resting.id);
                book.order_index.erase(resting.id);
                lvl.total_qty = Quantity(lvl.total_qty.value - resting.qty.value);
                lvl.orders.pop_front();
                if (lvl.orders.empty()) {
                    opposite.erase(it);
                    level_erased = true;
                }
                continue;
            }
            int64_t q = std::min(inc.qty.value, resting.qty.value);
            Trade t;
            t.buy_order_id = is_buy ? inc.id : resting.id;
            t.sell_order_id = is_buy ? resting.id : inc.id;
            t.price = resting.price;
            t.qty = Quantity(q);
            t.ts = inc.ts;
            t.symbol = inc.symbol;
            trades.push_back(t);
            inc.qty = Quantity(inc.qty.value - q);
            resting.qty = Quantity(resting.qty.value - q);
            lvl.total_qty = Quantity(lvl.total_qty.value - q);
            if (resting.qty.value == 0) {
                book.order_index.erase(resting.id);
                lvl.orders.pop_front();
            }
        }
        if (!level_erased && lvl.orders.empty()) opposite.erase(it);
    }

    if (inc.qty.value > 0 && (inc.type == OrderType::Limit || inc.type == OrderType::StopLimit)) {
        book.add_order(inc);
    }
    // market remainder is cancelled (no rest)
    return trades;
}

bool Engine::crosses_self(const Order& ord) const {
    if (ord.account_id == 0) return false;
    const bool is_buy = ord.side == Side::Buy;
    const bool limit = ord.type == OrderType::Limit || ord.type == OrderType::StopLimit;
    const auto& opposite = is_buy ? book_.asks : book_.bids;
    for (const auto& entry : opposite) {
        if (limit && (is_buy ? entry.first.value > ord.price.value
                             : entry.first.value < ord.price.value)) {
            continue;
        }
        for (const auto& resting : entry.second.orders) {
            if (resting.account_id == ord.account_id) return true;
        }
    }
    return false;
}

void Engine::cancel_self_resting(const Order& ord) {
    if (ord.account_id == 0) return;
    const bool is_buy = ord.side == Side::Buy;
    const bool limit = ord.type == OrderType::Limit || ord.type == OrderType::StopLimit;
    const auto& opposite = is_buy ? book_.asks : book_.bids;
    std::vector<OrderId> ids;
    for (const auto& entry : opposite) {
        if (limit && (is_buy ? entry.first.value > ord.price.value
                             : entry.first.value < ord.price.value)) {
            continue;
        }
        for (const auto& resting : entry.second.orders) {
            if (resting.account_id == ord.account_id) ids.push_back(resting.id);
        }
    }
    for (OrderId id : ids) {
        if (!book_.cancel_order(id)) continue;
        Event ev;
        ev.type = EventType::OrderCancelled;
        OrderCancelledPayload p;
        p.id = id;
        ev.payload = p;
        log_.append(ev);
    }
}

std::vector<Trade> Engine::execute(const Order& ord) {
    SelfTradePolicy eff = self_trade_policy_;
    if (eff == SelfTradePolicy::RejectIncoming) eff = SelfTradePolicy::CancelResting;
    std::vector<OrderId> cancelled_self;
    auto trades = match_order(book_, ord, eff, &cancelled_self);
    for (OrderId cid : cancelled_self) {
        Event ce;
        ce.ts = ord.ts;
        ce.type = EventType::OrderCancelled;
        OrderCancelledPayload cp;
        cp.id = cid;
        ce.payload = cp;
        log_.append(ce);
    }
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
    return trades;
}

std::vector<Trade> Engine::trigger_stops(const std::vector<Trade>& trades) {
    std::vector<Trade> all;
    std::vector<int64_t> pending_prices;
    for (const auto& t : trades) pending_prices.push_back(t.price.value);

    auto triggers = [&](const Order& stop, const std::vector<int64_t>& prices) {
        for (int64_t price : prices) {
            if (stop.side == Side::Buy ? price >= stop.stop_price.value
                                       : price <= stop.stop_price.value) {
                return true;
            }
        }
        // Quote trigger: a buy stop fires when the best ask is at or above
        // the stop price; a sell stop fires when the best bid is at or
        // below it.
        if (stop.side == Side::Buy) {
            auto ask = book_.best_ask();
            return ask && ask->value >= stop.stop_price.value;
        }
        auto bid = book_.best_bid();
        return bid && bid->value <= stop.stop_price.value;
    };

    for (;;) {
        // Find every stop hit by the current prices/quote first.
        std::vector<size_t> idxs;
        for (size_t i = 0; i < stop_orders_.size(); ++i) {
            if (triggers(stop_orders_[i], pending_prices)) idxs.push_back(i);
        }
        if (idxs.empty()) break;

        // Gather and remove them (reverse order to keep indices valid).
        std::vector<Order> batch;
        batch.reserve(idxs.size());
        for (auto it = idxs.rbegin(); it != idxs.rend(); ++it) {
            batch.push_back(stop_orders_[*it]);
            stop_orders_.erase(stop_orders_.begin() + static_cast<std::ptrdiff_t>(*it));
        }
        std::reverse(batch.begin(), batch.end());

        SelfTradePolicy eff = (self_trade_policy_ == SelfTradePolicy::Allow)
                                 ? SelfTradePolicy::Allow
                                 : SelfTradePolicy::CancelResting;

        std::vector<int64_t> new_prices;
        for (Order o : batch) {
            o.type = (o.type == OrderType::Stop) ? OrderType::Market : OrderType::Limit;
            o.original_qty = o.qty;

            // Run matching first so self-trade cancels precede StopTriggered.
            std::vector<OrderId> cancelled_self;
            auto nt = match_order(book_, o, eff, &cancelled_self);

            for (OrderId cid : cancelled_self) {
                Event ce;
                ce.ts = o.ts;
                ce.type = EventType::OrderCancelled;
                OrderCancelledPayload cp;
                cp.id = cid;
                ce.payload = cp;
                log_.append(ce);
            }

            Event ev;
            ev.ts = o.ts;
            ev.type = EventType::StopTriggered;
            StopTriggeredPayload sp;
            sp.order = o;
            ev.payload = sp;
            log_.append(ev);

            for (const auto& t : nt) {
                Event te;
                te.ts = t.ts;
                te.type = EventType::TradeExecuted;
                TradePayload tp;
                tp.trade = t;
                te.payload = tp;
                log_.append(te);
            }
            if (o.type == OrderType::Market) {
                int64_t filled = 0;
                for (const auto& t : nt) filled += t.qty.value;
                if (filled < o.qty.value) {
                    Event ce;
                    ce.ts = o.ts;
                    ce.type = EventType::OrderCancelled;
                    OrderCancelledPayload cp;
                    cp.id = o.id;
                    ce.payload = cp;
                    log_.append(ce);
                }
            }

            for (const auto& t : nt) {
                all.push_back(t);
                new_prices.push_back(t.price.value);
            }
        }
        pending_prices = new_prices;
        if (new_prices.empty()) {
            // Still check quote-only triggers next round; clear prices so only quote applies.
            pending_prices.clear();
            // Avoid infinite loop: if no new prices and no quote-triggered stops, idxs empty next.
        }
    }
    return all;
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

    if (has_order(incoming.id)) return reject("duplicate order id");

    Order ord = incoming;
    ord.original_qty = ord.qty;
    std::string reason;
    if (!valid_order(ord, reason)) return reject(reason);

    if (self_trade_policy_ == SelfTradePolicy::RejectIncoming && !is_stop(ord.type) &&
        crosses_self(ord)) {
        return reject("self-trade prevented");
    }

    if (ord.ts == 0) ord.ts = book_.next_ts();
    else book_.seq_counter = std::max(book_.seq_counter, ord.ts);

    if (is_stop(ord.type)) {
        Event acc;
        acc.ts = ord.ts;
        acc.type = EventType::OrderAccepted;
        OrderAcceptedPayload ap;
        ap.order = ord;
        acc.payload = ap;
        log_.append(acc);
        stop_orders_.push_back(ord);
        res.accepted = true;
        return res;
    }

    // Run matching first so self-trade cancels can be logged before the
    // OrderAccepted event (replay correctness).
    SelfTradePolicy policy = self_trade_policy_;
    std::vector<OrderId> cancelled_self;
    auto trades = match_order(book_, ord, policy, &cancelled_self);

    // Log self-trade cancels before OrderAccepted.
    for (OrderId cid : cancelled_self) {
        Event ce;
        ce.ts = ord.ts;
        ce.type = EventType::OrderCancelled;
        OrderCancelledPayload cp;
        cp.id = cid;
        ce.payload = cp;
        log_.append(ce);
    }

    Event acc;
    acc.ts = ord.ts;
    acc.type = EventType::OrderAccepted;
    OrderAcceptedPayload ap;
    ap.order = ord;
    acc.payload = ap;
    log_.append(acc);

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

    res.trades = trades;
    auto stop_trades = trigger_stops(res.trades);
    res.trades.insert(res.trades.end(), stop_trades.begin(), stop_trades.end());
    res.accepted = true;
    return res;
}

bool Engine::has_order(OrderId id) const {
    if (book_.has_order(id)) return true;
    return std::any_of(stop_orders_.begin(), stop_orders_.end(),
                       [id](const Order& o) { return o.id == id; });
}

bool Engine::cancel(OrderId id) {
    bool cancelled = false;
    if (book_.has_order(id)) {
        cancelled = book_.cancel_order(id);
    } else {
        auto it = std::find_if(stop_orders_.begin(), stop_orders_.end(),
                               [id](const Order& o) { return o.id == id; });
        if (it != stop_orders_.end()) {
            stop_orders_.erase(it);
            cancelled = true;
        }
    }
    if (!cancelled) return false;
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

    auto stop_it = std::find_if(stop_orders_.begin(), stop_orders_.end(),
                                [id](const Order& o) { return o.id == id; });
    if (stop_it != stop_orders_.end()) {
        Order newo = *stop_it;
        stop_orders_.erase(stop_it);
        newo.price = new_price;
        newo.qty = new_qty;
        newo.original_qty = new_qty;
        newo.ts = book_.next_ts();

        Event ce;
        ce.ts = newo.ts;
        ce.type = EventType::OrderCancelled;
        OrderCancelledPayload cp;
        cp.id = id;
        ce.payload = cp;
        log_.append(ce);

        Event ae;
        ae.ts = newo.ts;
        ae.type = EventType::OrderAccepted;
        OrderAcceptedPayload ap;
        ap.order = newo;
        ae.payload = ap;
        log_.append(ae);

        Event re;
        re.ts = newo.ts;
        re.type = EventType::OrderReplaced;
        OrderReplacedPayload rp;
        rp.old_id = id;
        rp.new_order = newo;
        re.payload = rp;
        log_.append(re);

        stop_orders_.push_back(newo);
        return true;
    }

    auto old = book_.find_order(id);
    if (!old) return false;

    Order newo = *old;
    newo.price = new_price;
    newo.qty = new_qty;
    newo.original_qty = new_qty;

    // RejectIncoming check before cancelling the old order.
    if (self_trade_policy_ == SelfTradePolicy::RejectIncoming &&
        !is_stop(newo.type) && crosses_self(newo)) {
        Event ev;
        ev.ts = book_.seq_counter;
        ev.type = EventType::OrderRejected;
        OrderRejectedPayload p;
        p.id = id;
        p.reason = "self-trade prevented";
        ev.payload = p;
        log_.append(ev);
        return false;
    }

    book_.cancel_order(id);
    newo.ts = book_.next_ts();

    SelfTradePolicy eff = (self_trade_policy_ == SelfTradePolicy::CancelResting)
                             ? SelfTradePolicy::CancelResting
                             : SelfTradePolicy::Allow;
    std::vector<OrderId> cancelled_self;
    auto trades = match_order(book_, newo, eff, &cancelled_self);

    // Log self-trade cancels before OrderAccepted.
    for (OrderId cid : cancelled_self) {
        Event ce2;
        ce2.ts = newo.ts;
        ce2.type = EventType::OrderCancelled;
        OrderCancelledPayload cp2;
        cp2.id = cid;
        ce2.payload = cp2;
        log_.append(ce2);
    }

    Event ce;
    ce.type = EventType::OrderCancelled;
    ce.ts = newo.ts;
    OrderCancelledPayload cp;
    cp.id = id;
    ce.payload = cp;
    log_.append(ce);

    Event ae;
    ae.type = EventType::OrderAccepted;
    ae.ts = newo.ts;
    OrderAcceptedPayload ap;
    ap.order = newo;
    ae.payload = ap;
    log_.append(ae);

    for (const auto& t : trades) {
        Event te;
        te.ts = t.ts;
        te.type = EventType::TradeExecuted;
        TradePayload tp;
        tp.trade = t;
        te.payload = tp;
        log_.append(te);
    }
    if (newo.type == OrderType::Market) {
        int64_t filled = 0;
        for (const auto& t : trades) filled += t.qty.value;
        if (filled < newo.qty.value) {
            Event ce3;
            ce3.ts = newo.ts;
            ce3.type = EventType::OrderCancelled;
            OrderCancelledPayload cp3;
            cp3.id = newo.id;
            ce3.payload = cp3;
            log_.append(ce3);
        }
    }

    Event re;
    re.type = EventType::OrderReplaced;
    re.ts = newo.ts;
    OrderReplacedPayload rp;
    rp.old_id = id;
    rp.new_order = newo;
    re.payload = rp;
    log_.append(re);

    trigger_stops(trades);
    return true;
}

void Engine::compact_log() {
    log_.compact(book_, stop_orders_);
}

} // namespace me
