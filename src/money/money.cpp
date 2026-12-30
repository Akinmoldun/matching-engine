#include "money/money.hpp"

namespace me {

std::optional<int64_t> checked_mul(int64_t a, int64_t b) {
#if defined(__SIZEOF_INT128__)
    __extension__ __int128 r = (__int128)a * (__int128)b;
    if (r < INT64_MIN || r > INT64_MAX) return std::nullopt;
    return (int64_t)r;
#else
    // Portable fallback (e.g. MSVC): check bounds before multiplying.
    if (a == 0 || b == 0) return 0;
    if (a > 0) {
        if (b > 0) {
            if (a > INT64_MAX / b) return std::nullopt;
        } else {
            if (b < INT64_MIN / a) return std::nullopt;
        }
    } else {
        if (b > 0) {
            if (a < INT64_MIN / b) return std::nullopt;
        } else {
            if (a < INT64_MAX / b) return std::nullopt;
        }
    }
    return a * b;
#endif
}

} // namespace me
