#include "matching/engine.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    me::Engine engine;
    std::string file;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--orders" && i + 1 < argc) file = argv[++i];
    }
    if (file.empty()) {
        // demo
        me::Order o1{1, me::Side::Sell, me::OrderType::Limit, me::Price(1000), me::Quantity(10), me::Quantity(10), 0, 0};
        me::Order o2{2, me::Side::Buy, me::OrderType::Limit, me::Price(1005), me::Quantity(6), me::Quantity(6), 0, 0};
        engine.process(o1);
        auto r = engine.process(o2);
        for (const auto& t : r.trades)
            std::cout << "TRADE price=" << t.price.value << " qty=" << t.qty.value
                      << " buy=" << t.buy_order_id << " sell=" << t.sell_order_id << "\n";
        std::cout << "best_bid=" << (engine.book().best_bid() ? engine.book().best_bid()->value : -1)
                  << " best_ask=" << (engine.book().best_ask() ? engine.book().best_ask()->value : -1) << "\n";
        return 0;
    }
    std::ifstream in(file);
    if (!in) { std::cerr << "cannot open " << file << "\n"; return 1; }
    std::string line;
    // CSV: side,price,qty[,id]  side: buy/sell
    me::OrderId next_id = 1;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string side, price, qty, idstr;
        std::getline(ss, side, ',');
        std::getline(ss, price, ',');
        std::getline(ss, qty, ',');
        std::getline(ss, idstr, ',');
        me::Side s = (side == "buy" || side == "BUY" || side == "B") ? me::Side::Buy : me::Side::Sell;
        me::OrderId id = idstr.empty() ? next_id++ : std::stoull(idstr);
        me::Order o{id, s, me::OrderType::Limit, me::Price(std::stoll(price)), me::Quantity(std::stoll(qty)), me::Quantity(std::stoll(qty)), 0, 0};
        auto r = engine.process(o);
        for (const auto& t : r.trades)
            std::cout << "TRADE price=" << t.price.value << " qty=" << t.qty.value
                      << " buy=" << t.buy_order_id << " sell=" << t.sell_order_id << "\n";
        if (!r.accepted) std::cerr << "REJECTED id=" << id << " " << r.reject_reason << "\n";
    }
    return 0;
}
