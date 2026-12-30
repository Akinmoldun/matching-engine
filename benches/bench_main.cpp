#include "matching/engine.hpp"
#include "book/order_book.hpp"
#include "order/order.hpp"
#include <benchmark/benchmark.h>
#include <vector>

using namespace me;

static void BM_AddOrder(benchmark::State& state) {
    for (auto _ : state) {
        OrderBook b;
        Order o{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 1, 0};
        b.add_order(o);
        benchmark::DoNotOptimize(b.best_bid());
    }
}
BENCHMARK(BM_AddOrder);

static void BM_MatchOne(benchmark::State& state) {
    for (auto _ : state) {
        OrderBook b;
        match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 1, 0});
        auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 2, 0});
        benchmark::DoNotOptimize(trades.size());
    }
}
BENCHMARK(BM_MatchOne);

static void BM_ProcessN(benchmark::State& state) {
    const int64_t n = state.range(0);
    for (auto _ : state) {
        Engine e;
        for (int64_t i = 0; i < n; i++) {
            if (i % 2 == 0)
                e.process(Order{static_cast<uint64_t>(i+1), Side::Sell, OrderType::Limit, Price(1000 + (i % 5)), Quantity(10), Quantity(10), 0, 0});
            else
                e.process(Order{static_cast<uint64_t>(i+1), Side::Buy, OrderType::Limit, Price(1005), Quantity(10), Quantity(10), 0, 0});
        }
    }
}
BENCHMARK(BM_ProcessN)->Arg(1000)->Arg(10000);

static void BM_Cancel(benchmark::State& state) {
    for (auto _ : state) {
        OrderBook b;
        b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 1, 0});
        b.cancel_order(1);
    }
}
BENCHMARK(BM_Cancel);

BENCHMARK_MAIN();
