#include "events/event.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace me {

namespace {
void wu64(std::vector<uint8_t>& b, uint64_t v){ for(int i=0;i<8;i++){ b.push_back((uint8_t)(v>>(i*8))); } }
void wi64(std::vector<uint8_t>& b, int64_t v){ wu64(b,(uint64_t)v); }
void wu8(std::vector<uint8_t>& b, uint8_t v){ b.push_back(v); }
void wu32(std::vector<uint8_t>& b, uint32_t v){ for(int i=0;i<4;i++) b.push_back((uint8_t)(v>>(i*8))); }

// (helpers below use unsigned loop indexes to keep -Wsign-conversion clean)
void wstr2(std::vector<uint8_t>& b, std::string_view s){
    wu32(b, (uint32_t)s.size());
    for(char c: s) b.push_back((uint8_t)c);
}
uint64_t ru64(const std::vector<uint8_t>& b, size_t& off){
    if (off + 8 > b.size()) throw std::runtime_error("truncated event data");
    uint64_t v=0; for(size_t i=0;i<8;i++) v |= (uint64_t)b[off+i]<<(i*8); off+=8; return v;
}
int64_t ri64(const std::vector<uint8_t>& b, size_t& off){ return (int64_t)ru64(b,off); }
uint8_t ru8(const std::vector<uint8_t>& b, size_t& off){
    if (off + 1 > b.size()) throw std::runtime_error("truncated event data");
    return b[off++];
}
uint32_t ru32(const std::vector<uint8_t>& b, size_t& off){
    if (off + 4 > b.size()) throw std::runtime_error("truncated event data");
    uint32_t v=0; for(size_t i=0;i<4;i++) v |= (uint32_t)b[off+i]<<(i*8); off+=4; return v;
}
std::string rstr(const std::vector<uint8_t>& b, size_t& off){
    uint32_t n = ru32(b,off);
    if (off + n > b.size()) throw std::runtime_error("truncated event data");
    std::string s(b.begin()+static_cast<std::ptrdiff_t>(off),
                  b.begin()+static_cast<std::ptrdiff_t>(off+n));
    off += n;
    return s;
}

void write_order(std::vector<uint8_t>& b, const Order& o){
    wu64(b,o.id);
    wu8(b,(uint8_t)o.side);
    wu8(b,(uint8_t)o.type);
    wi64(b,o.price.value);
    wi64(b,o.qty.value);
    wi64(b,o.original_qty.value);
    wu64(b,o.ts);
    wu64(b,o.account_id);
    wi64(b,o.stop_price.value);
    wstr2(b,o.symbol.view());
}
Order read_order(const std::vector<uint8_t>& b, size_t& off){
    Order o;
    o.id = ru64(b,off);
    o.side = (Side)ru8(b,off);
    o.type = (OrderType)ru8(b,off);
    o.price = Price(ri64(b,off));
    o.qty = Quantity(ri64(b,off));
    o.original_qty = Quantity(ri64(b,off));
    o.ts = ru64(b,off);
    o.account_id = ru64(b,off);
    o.stop_price = Price(ri64(b,off));
    o.symbol = rstr(b,off);
    return o;
}
void write_trade(std::vector<uint8_t>& b, const Trade& t){
    wu64(b,t.buy_order_id);
    wu64(b,t.sell_order_id);
    wi64(b,t.price.value);
    wi64(b,t.qty.value);
    wu64(b,t.ts);
    wstr2(b,t.symbol.view());
}
Trade read_trade(const std::vector<uint8_t>& b, size_t& off){
    Trade t;
    t.buy_order_id = ru64(b,off);
    t.sell_order_id = ru64(b,off);
    t.price = Price(ri64(b,off));
    t.qty = Quantity(ri64(b,off));
    t.ts = ru64(b,off);
    t.symbol = rstr(b,off);
    return t;
}
}

std::vector<uint8_t> serialize_events(const std::vector<Event>& events){
    std::vector<uint8_t> b;
    wu64(b, events.size());
    for (const auto& e : events) {
        wu64(b, e.seq);
        wu64(b, e.ts);
        wu8(b, (uint8_t)e.type);
        switch (e.type) {
            case EventType::OrderAccepted:
                write_order(b, std::get<OrderAcceptedPayload>(e.payload).order);
                break;
            case EventType::OrderRejected: {
                auto& p = std::get<OrderRejectedPayload>(e.payload);
                wu64(b, p.id);
                wstr2(b, p.reason);
                break;
            }
            case EventType::TradeExecuted:
                write_trade(b, std::get<TradePayload>(e.payload).trade);
                break;
            case EventType::OrderCancelled:
                wu64(b, std::get<OrderCancelledPayload>(e.payload).id);
                break;
            case EventType::OrderReplaced: {
                auto& p = std::get<OrderReplacedPayload>(e.payload);
                wu64(b, p.old_id);
                write_order(b, p.new_order);
                break;
            }
            case EventType::StopTriggered:
                write_order(b, std::get<StopTriggeredPayload>(e.payload).order);
                break;
        }
    }
    return b;
}

std::vector<Event> deserialize_events(const std::vector<uint8_t>& data){
    std::vector<Event> events;
    size_t off = 0;
    uint64_t n = ru64(data, off);
    for (uint64_t i=0;i<n;i++){
        Event e;
        e.seq = ru64(data, off);
        e.ts = ru64(data, off);
        e.type = (EventType)ru8(data, off);
        switch (e.type) {
            case EventType::OrderAccepted: {
                OrderAcceptedPayload p; p.order = read_order(data, off); e.payload = p; break;
            }
            case EventType::OrderRejected: {
                OrderRejectedPayload p; p.id = ru64(data,off); p.reason = rstr(data,off); e.payload = p; break;
            }
            case EventType::TradeExecuted: {
                TradePayload p; p.trade = read_trade(data, off); e.payload = p; break;
            }
            case EventType::OrderCancelled: {
                OrderCancelledPayload p; p.id = ru64(data,off); e.payload = p; break;
            }
            case EventType::OrderReplaced: {
                OrderReplacedPayload p; p.old_id = ru64(data,off); p.new_order = read_order(data,off); e.payload = p; break;
            }
            case EventType::StopTriggered: {
                StopTriggeredPayload p; p.order = read_order(data,off); e.payload = p; break;
            }
        }
        events.push_back(e);
    }
    return events;
}

} // namespace me
