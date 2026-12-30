#pragma once
#include "order/order.hpp"
#include <cstdint>
#include <istream>
#include <string>

namespace me {

// Text market-data feed adapter. Reads one order message per CSV line:
//   symbol,side,type,price,qty[,stop_price][,id]
// side: buy|sell
// type: limit|market|stop|stoplimit
// price and stop_price are integer ticks. For market orders price may be empty or 0.
// Lines that are blank, start with '#', or start with "symbol," (header) are skipped.
// Malformed lines are skipped and counted in skipped().
class CsvFeed {
public:
    explicit CsvFeed(std::istream& in);

    // Reads the next valid message. Returns false at end of stream.
    bool next(Order& out);

    const std::string& last_error() const { return error_; }
    uint64_t skipped() const { return skipped_; }

private:
    std::istream& in_;
    OrderId next_id_ = 1;
    std::string error_;
    uint64_t skipped_ = 0;
};

} // namespace me
