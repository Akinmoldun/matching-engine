#pragma once
#include "order/order.hpp"
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace me {

enum class EventType {
    OrderAccepted,
    OrderRejected,
    TradeExecuted,
    OrderCancelled,
    OrderReplaced,
    StopTriggered,
};

struct OrderAcceptedPayload { Order order; };
struct OrderRejectedPayload { OrderId id; std::string reason; };
struct TradePayload { Trade trade; };
struct OrderCancelledPayload { OrderId id; };
struct OrderReplacedPayload { OrderId old_id; Order new_order; };
struct StopTriggeredPayload { Order order; }; // order converted to Market or Limit

struct Event {
    uint64_t seq = 0;
    uint64_t ts = 0;
    EventType type = EventType::OrderAccepted;
    std::variant<OrderAcceptedPayload, OrderRejectedPayload, TradePayload,
                 OrderCancelledPayload, OrderReplacedPayload, StopTriggeredPayload> payload;
};

// Serialization helpers
std::vector<uint8_t> serialize_events(const std::vector<Event>& events);
std::vector<Event> deserialize_events(const std::vector<uint8_t>& data);

} // namespace me
