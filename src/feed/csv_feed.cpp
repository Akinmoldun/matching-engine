#include "feed/csv_feed.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace me {

namespace {

std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> out;
    std::string field;
    std::istringstream ss(line);
    while (std::getline(ss, field, ',')) out.push_back(trim(field));
    if (!line.empty() && line.back() == ',') out.emplace_back();
    return out;
}

bool parse_i64(const std::string& text, int64_t& value) {
    if (text.empty()) return false;
    try {
        size_t used = 0;
        long long v = std::stoll(text, &used);
        if (used != text.size()) return false;
        value = static_cast<int64_t>(v);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

CsvFeed::CsvFeed(std::istream& in) : in_(in) {}

bool CsvFeed::next(Order& out) {
    std::string line;
    while (std::getline(in_, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        auto f = split_csv(t);
        if (f.size() < 5) {
            ++skipped_;
            error_ = "line has too few fields: " + t;
            continue;
        }
        const std::string sym_lower = lower(f[0]);
        if (sym_lower == "symbol") continue; // header

        const std::string side = lower(f[1]);
        const std::string type = lower(f[2]);

        Order o;
        try {
            o.symbol = f[0];
        } catch (const std::invalid_argument&) {
            ++skipped_;
            error_ = "symbol is longer than 16 characters in line: " + t;
            continue;
        }
        if (side == "buy" || side == "b") o.side = Side::Buy;
        else if (side == "sell" || side == "s") o.side = Side::Sell;
        else {
            ++skipped_;
            error_ = "bad side in line: " + t;
            continue;
        }

        if (type == "limit") o.type = OrderType::Limit;
        else if (type == "market") o.type = OrderType::Market;
        else if (type == "stop") o.type = OrderType::Stop;
        else if (type == "stoplimit" || type == "stop_limit" || type == "stop-limit") o.type = OrderType::StopLimit;
        else {
            ++skipped_;
            error_ = "bad type in line: " + t;
            continue;
        }

        int64_t price = 0;
        int64_t qty = 0;
        if (!parse_i64(f[3], price) || !parse_i64(f[4], qty)) {
            ++skipped_;
            error_ = "bad price or qty in line: " + t;
            continue;
        }
        o.price = Price(price);
        o.qty = Quantity(qty);
        o.original_qty = o.qty;

        if (f.size() > 5 && !f[5].empty()) {
            int64_t stop_price = 0;
            if (!parse_i64(f[5], stop_price)) {
                ++skipped_;
                error_ = "bad stop price in line: " + t;
                continue;
            }
            o.stop_price = Price(stop_price);
        }
        if (f.size() > 6 && !f[6].empty()) {
            int64_t id = 0;
            if (!parse_i64(f[6], id) || id <= 0) {
                ++skipped_;
                error_ = "bad id in line: " + t;
                continue;
            }
            o.id = static_cast<OrderId>(id);
        } else {
            o.id = next_id_++;
        }

        out = o;
        return true;
    }
    return false;
}

} // namespace me
