#include "money/money.hpp"

namespace me {

std::optional<int64_t> checked_mul(int64_t a, int64_t b) {
    __int128 r = (__int128)a * (__int128)b;
    if (r < INT64_MIN || r > INT64_MAX) return std::nullopt;
    return (int64_t)r;
}

} // namespace me
