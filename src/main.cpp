#include "engine/sharded_engine.hpp"
#include "feed/csv_feed.hpp"
#include "matching/engine.hpp"
#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

void print_trades(const std::vector<me::Trade>& trades, std::string_view symbol = {}) {
    for (const auto& t : trades) {
        std::cout << "TRADE";
        if (!symbol.empty()) std::cout << " symbol=" << symbol;
        std::cout << " price=" << t.price.value << " qty=" << t.qty.value
                  << " buy=" << t.buy_order_id << " sell=" << t.sell_order_id << "\n";
    }
}

int run_orders(const std::string& file) {
    me::Engine engine;
    std::ifstream in(file);
    if (!in) { std::cerr << "cannot open " << file << "\n"; return 1; }
    std::string line;
    // CSV: side,price,qty[,id]  side: buy/sell
    me::OrderId next_id = 1;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        // skip header lines
        std::string trimmed = line;
        // trim leading spaces
        size_t b = trimmed.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) continue;
        trimmed = trimmed.substr(b);
        if (trimmed.rfind("side", 0) == 0) continue; // header

        std::stringstream ss(line);
        std::string side, price, qty, idstr;
        std::getline(ss, side, ',');
        std::getline(ss, price, ',');
        std::getline(ss, qty, ',');
        std::getline(ss, idstr, ',');

        // trim fields
        auto trimf = [](std::string& s) {
            size_t a = s.find_first_not_of(" \t\r\n");
            size_t c = s.find_last_not_of(" \t\r\n");
            if (a == std::string::npos) { s.clear(); return; }
            s = s.substr(a, c - a + 1);
        };
        trimf(side); trimf(price); trimf(qty); trimf(idstr);

        me::Side s;
        std::string sl = side;
        std::transform(sl.begin(), sl.end(), sl.begin(), [](unsigned char ch){ return static_cast<char>(std::tolower(ch)); });
        if (sl == "buy" || sl == "b") s = me::Side::Buy;
        else if (sl == "sell" || sl == "s") s = me::Side::Sell;
        else { std::cerr << "SKIP bad side: " << side << "\n"; continue; }

        // parse numbers safely
        auto parse_ll = [](const std::string& t, long long& v) {
            if (t.empty()) return false;
            try {
                size_t used = 0;
                v = std::stoll(t, &used);
                return used == t.size();
            } catch (...) {
                return false;
            }
        };
        long long pv = 0, qv = 0;
        if (!parse_ll(price, pv) || !parse_ll(qty, qv)) {
            std::cerr << "SKIP bad price/qty line: " << line << "\n";
            continue;
        }
        me::OrderId id = next_id;
        if (!idstr.empty()) {
            try {
                size_t used = 0;
                unsigned long long uv = std::stoull(idstr, &used);
                if (used != idstr.size()) throw std::invalid_argument("bad");
                id = static_cast<me::OrderId>(uv);
            } catch (...) {
                std::cerr << "SKIP bad id line: " << line << "\n";
                continue;
            }
        } else {
            next_id++;
        }
        me::Order o{id, s, me::OrderType::Limit, me::Price(static_cast<int64_t>(pv)),
                    me::Quantity(static_cast<int64_t>(qv)), me::Quantity(static_cast<int64_t>(qv)), 0, 0};
        auto r = engine.process(o);
        print_trades(r.trades);
        if (!r.accepted) std::cerr << "REJECTED id=" << id << " " << r.reject_reason << "\n";
    }
    return 0;
}

int run_feed(const std::string& file) {
    std::ifstream in(file);
    if (!in) { std::cerr << "cannot open " << file << "\n"; return 1; }
    me::CsvFeed feed(in);
    me::ShardedEngine router;
    me::Order o;
    while (feed.next(o)) {
        auto r = router.submit(o);
        print_trades(r.trades, o.symbol.view());
        if (!r.accepted)
            std::cerr << "REJECTED symbol=" << o.symbol << " id=" << o.id
                      << " " << r.reject_reason << "\n";
    }
    if (feed.skipped() > 0)
        std::cerr << "SKIPPED " << feed.skipped() << " bad lines. Last error: "
                  << feed.last_error() << "\n";
    std::cout << "INSTRUMENTS " << router.instrument_count() << "\n";
    for (const auto& sym : router.symbols()) {
        auto bb = router.best_bid(sym);
        auto ba = router.best_ask(sym);
        std::cout << "BOOK symbol=" << sym
                  << " best_bid=" << (bb ? bb->value : -1)
                  << " best_ask=" << (ba ? ba->value : -1) << "\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string orders_file;
    std::string feed_file;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--orders" && i + 1 < argc) orders_file = argv[++i];
        else if (a == "--feed" && i + 1 < argc) feed_file = argv[++i];
    }
    if (!feed_file.empty()) return run_feed(feed_file);
    if (!orders_file.empty()) return run_orders(orders_file);

    // demo
    me::Engine engine;
    me::Order o1{1, me::Side::Sell, me::OrderType::Limit, me::Price(1000), me::Quantity(10), me::Quantity(10), 0, 0};
    me::Order o2{2, me::Side::Buy, me::OrderType::Limit, me::Price(1005), me::Quantity(6), me::Quantity(6), 0, 0};
    engine.process(o1);
    auto r = engine.process(o2);
    print_trades(r.trades);
    std::cout << "best_bid=" << (engine.book().best_bid() ? engine.book().best_bid()->value : -1)
              << " best_ask=" << (engine.book().best_ask() ? engine.book().best_ask()->value : -1) << "\n";
    return 0;
}
