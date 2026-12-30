#pragma once
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace me {

// Money as integer minor units + ISO-4217 currency (LedgerX style).
struct Money {
    int64_t minor;
    std::string currency;

    Money(int64_t m, std::string c) : minor(m), currency(std::move(c)) {
        if (minor <= 0) throw std::invalid_argument("amount must be > 0");
        if (currency.size() != 3) throw std::invalid_argument("currency must be ISO-4217");
        for (char ch : currency)
            if (ch < 'A' || ch > 'Z') throw std::invalid_argument("currency must be ISO-4217");
    }
};

// Price in integer ticks (minor units). Never floating point.
struct Price {
    int64_t value;
    Price() : value(0) {}
    explicit Price(int64_t v) : value(v) {}
    bool operator<(const Price& o) const { return value < o.value; }
    bool operator>(const Price& o) const { return value > o.value; }
    bool operator<=(const Price& o) const { return value <= o.value; }
    bool operator>=(const Price& o) const { return value >= o.value; }
    bool operator==(const Price& o) const { return value == o.value; }
    bool operator!=(const Price& o) const { return value != o.value; }
};

struct Quantity {
    int64_t value;
    Quantity() : value(0) {}
    explicit Quantity(int64_t v) : value(v) {}
    bool operator<(const Quantity& o) const { return value < o.value; }
    bool operator>(const Quantity& o) const { return value > o.value; }
    bool operator<=(const Quantity& o) const { return value <= o.value; }
    bool operator>=(const Quantity& o) const { return value >= o.value; }
    bool operator==(const Quantity& o) const { return value == o.value; }
    bool operator!=(const Quantity& o) const { return value != o.value; }
};

// Checked multiply of two int64 values, returns nullopt on overflow.
std::optional<int64_t> checked_mul(int64_t a, int64_t b);

} // namespace me

// hash support for Price in unordered_map (not needed for map) - for OrderId use uint64_t
namespace std {
template<> struct hash<me::Price> {
    size_t operator()(const me::Price& p) const noexcept { return hash<int64_t>()(p.value); }
};
}