#include "order/order.hpp"
#include <ostream>

namespace me {

std::ostream& operator<<(std::ostream& os, const Symbol& symbol) {
    return os << symbol.view();
}

} // namespace me
