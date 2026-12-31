#pragma once
#include "money/money.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <string_view>

namespace me {

using OrderId = uint64_t;

// Inline fixed-capacity instrument symbol (up to 16 bytes, zero padded).
// Copying an order or trade copies 16 bytes in place, with no heap allocation.
// Symbols longer than capacity are rejected instead of being truncated, so
// per-symbol routing never maps two instruments to the same shard.
class Symbol {
public:
    static constexpr size_t capacity = 16;

    Symbol() { data_.fill('\0'); }
    Symbol(const char* s)
        : Symbol(s == nullptr ? std::string_view{} : std::string_view(s)) {}
    Symbol(const std::string& s) : Symbol(std::string_view(s)) {}
    Symbol(std::string_view s) { assign(s); }

    Symbol& operator=(const char* s) {
        assign(s == nullptr ? std::string_view{} : std::string_view(s));
        return *this;
    }
    Symbol& operator=(const std::string& s) {
        assign(s);
        return *this;
    }
    Symbol& operator=(std::string_view s) {
        assign(s);
        return *this;
    }

    const char* data() const { return data_.data(); }
    size_t size() const {
        size_t n = 0;
        while (n < capacity && data_[n] != '\0') ++n;
        return n;
    }
    bool empty() const { return data_[0] == '\0'; }
    std::string_view view() const { return std::string_view(data_.data(), size()); }
    std::string str() const { return std::string(view()); }

    friend bool operator==(const Symbol& a, const Symbol& b) { return a.data_ == b.data_; }
    friend bool operator!=(const Symbol& a, const Symbol& b) { return !(a == b); }
    friend bool operator<(const Symbol& a, const Symbol& b) { return a.data_ < b.data_; }

private:
    void assign(std::string_view s) {
        if (s.size() > capacity)
            throw std::invalid_argument("symbol exceeds 16 characters");
        data_.fill('\0');
        if (!s.empty()) std::memcpy(data_.data(), s.data(), s.size());
    }
    std::array<char, capacity> data_;
};

std::ostream& operator<<(std::ostream& os, const Symbol& symbol);

enum class Side { Buy, Sell };
enum class OrderType { Limit, Market, Stop, StopLimit };

struct Order {
    OrderId id = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    Price price{};                       // limit price (ticks); ignored for market
    Quantity qty = Quantity(0);          // remaining qty
    Quantity original_qty = Quantity(0); // full incoming qty (set by Engine)
    uint64_t ts = 0;                     // arrival sequence for time priority
    uint64_t account_id = 0;
    Price stop_price{};                  // trigger price for Stop and StopLimit
    Symbol symbol = Symbol("DEFAULT");   // instrument symbol for sharded routing
};

struct Trade {
    OrderId buy_order_id = 0;
    OrderId sell_order_id = 0;
    Price price{};
    Quantity qty = Quantity(0);
    uint64_t ts = 0;
    Symbol symbol = Symbol("DEFAULT");
};

// Result type for operations
struct Error {
    std::string message;
};

} // namespace me

namespace std {
template <> struct hash<me::Symbol> {
    size_t operator()(const me::Symbol& s) const noexcept {
        size_t h = static_cast<size_t>(1469598103934665603ULL);
        const char* p = s.data();
        for (size_t i = 0; i < me::Symbol::capacity; ++i) {
            h ^= static_cast<unsigned char>(p[i]);
            h *= static_cast<size_t>(1099511628211ULL);
        }
        return h;
    }
};
} // namespace std
