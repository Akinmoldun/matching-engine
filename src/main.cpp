#include "cli.hpp"
#include "matching/engine.hpp"
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    std::string orders_file;
    std::string feed_file;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--orders" && i + 1 < argc) orders_file = argv[++i];
        else if (a == "--feed" && i + 1 < argc) feed_file = argv[++i];
    }
    if (!feed_file.empty()) return me::run_feed(feed_file);
    if (!orders_file.empty()) return me::run_orders(orders_file);

    // demo
    me::Engine engine;
    me::Order o1{1, me::Side::Sell, me::OrderType::Limit, me::Price(1000), me::Quantity(10), me::Quantity(10), 0, 0};
    me::Order o2{2, me::Side::Buy, me::OrderType::Limit, me::Price(1005), me::Quantity(6), me::Quantity(6), 0, 0};
    engine.process(o1);
    auto r = engine.process(o2);
    for (const auto& t : r.trades) {
        std::cout << "TRADE price=" << t.price.value << " qty=" << t.qty.value
                  << " buy=" << t.buy_order_id << " sell=" << t.sell_order_id << "\\n";
    }
    std::cout << "best_bid=" << (engine.book().best_bid() ? engine.book().best_bid()->value : -1)
              << " best_ask=" << (engine.book().best_ask() ? engine.book().best_ask()->value : -1) << "\\n";
    return 0;
}
