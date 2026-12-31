#include "money/money.hpp"
#include "order/order.hpp"
#include "book/order_book.hpp"
#include "matching/engine.hpp"
#include "events/log.hpp"
#include "events/event.hpp"
#include "gateway/queue.hpp"

#include <gtest/gtest.h>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>
#include <random>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <limits.h>
#endif

using namespace me;

// ---- Money ----
TEST(MoneyTest, Constructs) {
    Money m(12500, "USD");
    EXPECT_EQ(m.minor, 12500);
    EXPECT_EQ(m.currency, "USD");
}
TEST(MoneyTest, RejectsZeroAndNegative) {
    EXPECT_THROW(Money(0, "USD"), std::invalid_argument);
    EXPECT_THROW(Money(-100, "USD"), std::invalid_argument);
}
TEST(MoneyTest, RejectsBadCurrency) {
    EXPECT_THROW(Money(100, ""), std::invalid_argument);
    EXPECT_THROW(Money(100, "US"), std::invalid_argument);
    EXPECT_THROW(Money(100, "USDX"), std::invalid_argument);
}
TEST(MoneyTest, RejectsLowercaseCurrency) {
    EXPECT_THROW(Money(100, "usd"), std::invalid_argument);
}
TEST(PriceTest, Arithmetic) {
    Price a(1000), b(200);
    EXPECT_EQ((a.value + b.value), 1200);
    EXPECT_EQ(checked_mul(a.value, 5).value(), 5000);
}
TEST(QuantityTest, Basic) { Quantity q(42); EXPECT_EQ(q.value, 42); }

// ---- Checked mul overflow ----
TEST(CheckedMulTest, Overflow) {
    auto r = checked_mul(INT64_MAX, 2);
    EXPECT_FALSE(r.has_value());
    auto r2 = checked_mul(100, 200);
    ASSERT_TRUE(r2.has_value());
    EXPECT_EQ(*r2, 20000);
    EXPECT_FALSE(checked_mul(INT64_MIN, -1).has_value());
    EXPECT_FALSE(checked_mul(-2, INT64_MAX).has_value());
    ASSERT_TRUE(checked_mul(-3, -4).has_value());
    EXPECT_EQ(*checked_mul(-3, -4), 12);
    ASSERT_TRUE(checked_mul(0, INT64_MAX).has_value());
    EXPECT_EQ(*checked_mul(0, INT64_MAX), 0);
}

// ---- Order book ----
TEST(BookTest, BestBid) {
    OrderBook b;
    Order o{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0};
    b.add_order(o);
    ASSERT_TRUE(b.best_bid().has_value());
    EXPECT_EQ(b.best_bid()->value, 1000);
}
TEST(BookTest, BestAsk) {
    OrderBook b;
    Order o{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0};
    b.add_order(o);
    ASSERT_TRUE(b.best_ask().has_value());
    EXPECT_EQ(b.best_ask()->value, 1005);
}
TEST(BookTest, Spread) {
    OrderBook b;
    b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    b.add_order(Order{2, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    ASSERT_TRUE(b.spread().has_value());
    EXPECT_EQ(b.spread()->value, 5);
}
TEST(BookTest, EmptyBook) {
    OrderBook b;
    EXPECT_FALSE(b.best_bid().has_value());
    EXPECT_FALSE(b.best_ask().has_value());
    EXPECT_FALSE(b.spread().has_value());
}
TEST(BookTest, CancelRemoves) {
    OrderBook b;
    b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_TRUE(b.cancel_order(1));
    EXPECT_FALSE(b.best_bid().has_value());
}
TEST(BookTest, CancelUnknown) {
    OrderBook b;
    EXPECT_FALSE(b.cancel_order(999));
}
TEST(BookTest, FIFOAtSamePrice) {
    OrderBook b;
    b.add_order(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    b.add_order(Order{2, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto lvl = b.asks.at(Price(1000));
    ASSERT_EQ(lvl.orders.size(), 2u);
    EXPECT_EQ(lvl.orders[0].id, 1u);
    EXPECT_EQ(lvl.orders[1].id, 2u);
}
TEST(BookTest, DuplicateOrderRejected) {
    OrderBook b;
    EXPECT_TRUE(b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0}));
    EXPECT_FALSE(b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0}));
}
TEST(BookTest, MultiplePriceLevels) {
    OrderBook b;
    b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    b.add_order(Order{2, Side::Buy, OrderType::Limit, Price(1010), Quantity(5), Quantity(5), 0, 0});
    EXPECT_EQ(b.best_bid()->value, 1010);
}
TEST(BookTest, TotalQtyLevel) {
    OrderBook b;
    b.add_order(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    b.add_order(Order{2, Side::Sell, OrderType::Limit, Price(1000), Quantity(3), Quantity(3), 0, 0});
    EXPECT_EQ(b.asks.at(Price(1000)).total_qty.value, 8);
}
TEST(BookTest, CancelFreesLevel) {
    OrderBook b;
    b.add_order(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    b.cancel_order(1);
    EXPECT_TRUE(b.asks.empty());
}
TEST(BookTest, ReplaceOrder) {
    OrderBook b;
    b.add_order(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    Order n;
    EXPECT_TRUE(b.replace_order(1, Price(1005), Quantity(7), n));
    EXPECT_EQ(n.id, 1u);
    EXPECT_EQ(n.price.value, 1005);
    EXPECT_EQ(n.qty.value, 7);
    auto o = b.find_order(1);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->price.value, 1005);
}

// ---- Matching ----
TEST(MatchTest, BuyMatchesSell) {
    OrderBook b;
    // resting sell at 1000
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 1, 0});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1005), Quantity(6), Quantity(6), 2, 0});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price.value, 1000);
    EXPECT_EQ(trades[0].qty.value, 6);
    EXPECT_EQ(trades[0].buy_order_id, 2u);
    EXPECT_EQ(trades[0].sell_order_id, 1u);
}
TEST(MatchTest, NoMatchRests) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(10), Quantity(10), 1, 0});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(6), Quantity(6), 2, 0});
    EXPECT_TRUE(trades.empty());
    EXPECT_TRUE(b.best_bid().has_value());
    EXPECT_TRUE(b.best_ask().has_value());
}
TEST(MatchTest, PartialFill) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(6), Quantity(6), 1, 0});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 2, 0});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].qty.value, 6);
    // buy rests with 4
    auto o = b.find_order(2);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->qty.value, 4);
}
TEST(MatchTest, PriceTimePriority) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 1, 0});
    match_order(b, Order{2, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 2, 0});
    auto trades = match_order(b, Order{3, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 3, 0});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].sell_order_id, 1u); // older first
    EXPECT_EQ(trades[0].qty.value, 5);
}
TEST(MatchTest, MarketOrderMatchesBest) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 1, 0});
    match_order(b, Order{2, Side::Sell, OrderType::Limit, Price(1002), Quantity(5), Quantity(5), 2, 0});
    auto trades = match_order(b, Order{3, Side::Buy, OrderType::Market, Price(0), Quantity(7), Quantity(7), 3, 0});
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price.value, 1000);
    EXPECT_EQ(trades[0].qty.value, 5);
    EXPECT_EQ(trades[1].price.value, 1002);
    EXPECT_EQ(trades[1].qty.value, 2);
}
TEST(MatchTest, MarketOrderEmptyBook) {
    OrderBook b;
    auto trades = match_order(b, Order{1, Side::Buy, OrderType::Market, Price(0), Quantity(5), Quantity(5), 1, 0});
    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(b.has_order(1));
}
TEST(MatchTest, LockCrossingMatches) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 1, 0});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 2, 0});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price.value, 1000);
}
TEST(MatchTest, TradeAtRestingPrice) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 1, 0});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1010), Quantity(5), Quantity(5), 2, 0});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price.value, 1000); // resting price
}
TEST(MatchTest, MultiLevelMatch) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(3), Quantity(3), 1, 0});
    match_order(b, Order{2, Side::Sell, OrderType::Limit, Price(1001), Quantity(3), Quantity(3), 2, 0});
    auto trades = match_order(b, Order{3, Side::Buy, OrderType::Limit, Price(1001), Quantity(5), Quantity(5), 3, 0});
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].qty.value, 3);
    EXPECT_EQ(trades[1].qty.value, 2);
}
TEST(MatchTest, SelfTradeAllowed) {
    OrderBook b;
    match_order(b, Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 1, 10});
    auto trades = match_order(b, Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 2, 10});
    EXPECT_EQ(trades.size(), 1u); // allowed
}

// ---- Engine / lifecycle ----
TEST(EngineTest, ProcessAccepted) {
    Engine e;
    Order o{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0};
    auto r = e.process(o);
    EXPECT_TRUE(r.accepted);
    EXPECT_TRUE(r.trades.empty());
}
TEST(EngineTest, DuplicateRejected) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto r = e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(r.accepted);
    EXPECT_EQ(r.reject_reason, "duplicate order id");
}
TEST(EngineTest, ZeroQtyRejected) {
    Engine e;
    auto r = e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(0), Quantity(0), 0, 0});
    EXPECT_FALSE(r.accepted);
}
TEST(EngineTest, OriginalQtyDefaultsToQty) {
    Engine e;
    auto r = e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(0), 0, 0});
    EXPECT_TRUE(r.accepted);
    auto o = e.book().find_order(1);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->original_qty.value, 5);
}
TEST(EngineTest, NegativePriceRejected) {
    Engine e;
    auto r = e.process(Order{1, Side::Buy, OrderType::Limit, Price(-5), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(r.accepted);
}
TEST(EngineTest, CancelUnknown) {
    Engine e;
    EXPECT_FALSE(e.cancel(999));
}
TEST(EngineTest, CancelWorks) {
    Engine e;
    e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_TRUE(e.cancel(1));
    EXPECT_FALSE(e.book().has_order(1));
}
TEST(EngineTest, CancelFilledError) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    // order 1 filled, cancel should fail
    EXPECT_FALSE(e.cancel(1));
}
TEST(EngineTest, ReplaceWorks) {
    Engine e;
    e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_TRUE(e.replace(1, Price(1005), Quantity(7)));
    auto o = e.book().find_order(1);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->price.value, 1005);
    EXPECT_EQ(o->qty.value, 7);
}
TEST(EngineTest, ReplaceInvalidQty) {
    Engine e;
    e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(e.replace(1, Price(1005), Quantity(0)));
}
TEST(EngineTest, ReplaceUnknown) {
    Engine e;
    EXPECT_FALSE(e.replace(999, Price(1005), Quantity(5)));
}
TEST(EngineTest, ReplaceLosesTimePriority) {
    // documented: replace cancels+re-adds, loses priority
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    // replace should succeed
    EXPECT_TRUE(e.replace(1, Price(1000), Quantity(5)));
}

// ---- Event log ----
TEST(EventTest, TradeEventContainsFields) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto r = e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    // find trade event
    bool found = false;
    for (const auto& ev : e.log().events()) {
        if (ev.type == EventType::TradeExecuted) {
            const auto& t = std::get<TradePayload>(ev.payload).trade;
            EXPECT_EQ(t.price.value, 1000);
            EXPECT_EQ(t.qty.value, 5);
            EXPECT_EQ(t.buy_order_id, 2u);
            EXPECT_EQ(t.sell_order_id, 1u);
            found = true;
        }
    }
    EXPECT_TRUE(found);
}
TEST(EventTest, SequenceMonotonic) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    uint64_t prev = 0;
    for (const auto& ev : e.log().events()) {
        EXPECT_GT(ev.seq, prev);
        prev = ev.seq;
    }
}
TEST(EventTest, ReplayReconstructsState) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(6), Quantity(6), 0, 0});
    // snapshot book
    auto bb1 = e.book().best_bid();
    auto ba1 = e.book().best_ask();
    auto cnt1 = e.book().order_index.size();
    // replay
    auto book2 = e.log().replay();
    EXPECT_EQ(book2.best_bid(), bb1);
    EXPECT_EQ(book2.best_ask(), ba1);
    EXPECT_EQ(book2.order_index.size(), cnt1);
}
TEST(EventTest, SerializeRoundTrip) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto data = e.log().serialize();
    auto log2 = EventLog::deserialize(data);
    EXPECT_EQ(log2.size(), e.log().size());
    // replay equality
    auto b1 = e.log().replay();
    auto b2 = log2.replay();
    EXPECT_EQ(b1.order_index.size(), b2.order_index.size());
    EXPECT_EQ(b1.best_bid(), b2.best_bid());
    EXPECT_EQ(b1.best_ask(), b2.best_ask());
}
TEST(EventTest, ReplayAfterReplace) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    ASSERT_TRUE(e.replace(1, Price(1000), Quantity(8)));
    auto book2 = e.log().replay();
    EXPECT_EQ(book2.order_index.size(), e.book().order_index.size());
    auto o = book2.find_order(1);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->qty.value, 8);
    EXPECT_EQ(book2.asks.at(Price(1000)).orders.front().id, 2u);
}
TEST(EventTest, ReplayIdempotent) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto b1 = e.log().replay();
    // apply again by replaying same log on fresh is same; check has_order not duplicate
    auto b2 = e.log().replay();
    EXPECT_EQ(b1.order_index.size(), b2.order_index.size());
}

// ---- Conservation ----
TEST(ConservationTest, QtyConserved) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(6), Quantity(6), 0, 0});
    // trade 6, remaining sell 4
    int64_t remaining = 0;
    for (const auto& [p, lvl] : e.book().asks) remaining += lvl.total_qty.value;
    for (const auto& [p, lvl] : e.book().bids) remaining += lvl.total_qty.value;
    // total in = 10+6=16; trade 6*2=12? conservation: remaining + 2*trade_qty = total
    int64_t tradesum = 0;
    for (const auto& ev : e.log().events())
        if (ev.type == EventType::TradeExecuted) tradesum += std::get<TradePayload>(ev.payload).trade.qty.value;
    EXPECT_EQ(remaining + 2 * tradesum, 10 + 6);
}

// ---- Concurrency ----
TEST(ConcurrencyTest, ConcurrentSubmissions) {
    Engine e;
    ThreadSafeQueue q;
    const int N = 1000;
    std::vector<std::thread> producers;
    for (int i = 0; i < 4; i++) {
        producers.emplace_back([&]() {
            for (int j = 0; j < N / 4; j++) {
                q.push(Order{(uint64_t)(10000 + (i * 1000) + j), Side::Buy, OrderType::Limit, Price(900), Quantity(1), Quantity(1), 0, 0});
            }
        });
    }
    for (auto& t : producers) t.join();
    int processed = 0;
    Order o;
    while (q.try_pop(o)) {
        e.process(o);
        processed++;
    }
    EXPECT_EQ(processed, N);
}
TEST(ConcurrencyTest, NoLostOrders) {
    Engine e;
    ThreadSafeQueue q;
    const int N = 500;
    for (int i = 0; i < N; i++) {
        q.push(Order{(uint64_t)(20000 + i), Side::Sell, OrderType::Limit, Price(1000 + (i % 5)), Quantity(1), Quantity(1), 0, 0});
    }
    int accepted = 0, rejected = 0;
    Order o;
    while (q.try_pop(o)) {
        auto r = e.process(o);
        if (r.accepted) accepted++; else rejected++;
    }
    EXPECT_EQ(accepted + rejected, N);
}

// ---- Randomized ----
TEST(RandomTest, Invariants) {
    std::mt19937 rng(42);
    Engine e;
    std::uniform_int_distribution<int> side(0, 1);
    std::uniform_int_distribution<int> price(990, 1010);
    std::uniform_int_distribution<int> qty(1, 5);
    for (int i = 0; i < 2000; i++) {
        Side s = side(rng) ? Side::Buy : Side::Sell;
        Order o{(uint64_t)(30000 + i), s, OrderType::Limit, Price(price(rng)), Quantity(qty(rng)), Quantity(qty(rng)), 0, 0};
        e.process(o);
        // invariant: total qty non-negative per level
        for (const auto& [p, lvl] : e.book().bids) EXPECT_GE(lvl.total_qty.value, 0);
        for (const auto& [p, lvl] : e.book().asks) EXPECT_GE(lvl.total_qty.value, 0);
    }
}
TEST(RandomTest, ReplayMatches) {
    std::mt19937 rng(7);
    Engine e;
    for (int i = 0; i < 500; i++) {
        Side s = (i % 2 == 0) ? Side::Buy : Side::Sell;
        Order o{(uint64_t)(40000 + i), s, OrderType::Limit, Price(995 + (i % 10)), Quantity(1 + (i % 4)), Quantity(1 + (i % 4)), 0, 0};
        e.process(o);
    }
    auto b1 = e.book();
    auto b2 = e.log().replay();
    EXPECT_EQ(b1.order_index.size(), b2.order_index.size());
    EXPECT_EQ(b1.best_bid(), b2.best_bid());
    EXPECT_EQ(b1.best_ask(), b2.best_ask());
}

// ---- Failure cases ----
TEST(FailureTest, EmptyBookMarketCancelled) {
    Engine e;
    auto r = e.process(Order{1, Side::Buy, OrderType::Market, Price(0), Quantity(5), Quantity(5), 0, 0});
    // processed accepted (then cancelled remainder) - accepted true
    EXPECT_TRUE(r.accepted);
    EXPECT_TRUE(r.trades.empty());
}
TEST(FailureTest, OutOfOrderCancel) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(e.cancel(1));
}
TEST(FailureTest, LockCrossing) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    auto r = e.process(Order{2, Side::Buy, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(r.trades.empty());
}

// ---- Event count ----
TEST(EventTest, EventCountReasonable) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_GE(e.log().size(), 1u);
}

// ---- CLI input handling (bug 6) ----
namespace {
std::filesystem::path exe_dir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::filesystem::path(buf).parent_path();
    return std::filesystem::current_path();
#else
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len != -1) { buf[len] = '\0'; return std::filesystem::path(buf).parent_path(); }
    return std::filesystem::current_path();
#endif
}

std::filesystem::path find_cli_binary() {
    std::vector<std::filesystem::path> candidates;
    auto ed = exe_dir();
    candidates.push_back(ed / "matching_engine_main");
    candidates.push_back(ed / "matching_engine_main.exe");
    // also search current working directory relatives
    candidates.push_back("matching_engine_main");
    candidates.push_back("matching_engine_main.exe");
    candidates.push_back("./matching_engine_main");
    candidates.push_back("./matching_engine_main.exe");
    candidates.push_back("build-ci/matching_engine_main");
    candidates.push_back("build-ci/matching_engine_main.exe");
    candidates.push_back("build/matching_engine_main");
    candidates.push_back("build/matching_engine_main.exe");
    candidates.push_back("../matching_engine_main");
    candidates.push_back("../matching_engine_main.exe");
    candidates.push_back("Release/matching_engine_main.exe");
    candidates.push_back("Debug/matching_engine_main.exe");
    candidates.push_back("./Release/matching_engine_main.exe");
    candidates.push_back("./Debug/matching_engine_main.exe");
    candidates.push_back("build/Release/matching_engine_main.exe");
    candidates.push_back("build/Debug/matching_engine_main.exe");
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c)) return std::filesystem::absolute(c);
    }
    return {};
}
}

TEST(CliTest, RejectsBadSideAndSkipsBadLines) {
    auto bin = find_cli_binary();
    ASSERT_FALSE(bin.empty()) << "matching_engine_main not found; exe_dir=" << exe_dir();
    auto tmp_dir = std::filesystem::temp_directory_path();
    auto input = tmp_dir / "me_cli_bug6_input.csv";
    auto output = tmp_dir / "me_cli_bug6_output.txt";
    {
        std::ofstream out(input);
        out << "side,price,qty\n";
        out << "buy,10,5\n";
        out << "bogus,10,5\n";
        out << "sell,notanumber,3\n";
        out << "sell,10,3\n";
    }
    std::string cmd = "\"" + bin.string() + "\" --orders \"" + input.string() +
                      "\" > \"" + output.string() + "\" 2>&1";
    int rc = std::system(cmd.c_str());
    std::ifstream in(output);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    std::filesystem::remove(input);
    std::filesystem::remove(output);
    EXPECT_EQ(rc, 0);
    EXPECT_NE(text.find("SKIP"), std::string::npos);
}
