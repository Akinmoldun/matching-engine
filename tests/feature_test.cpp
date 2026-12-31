#include "money/money.hpp"
#include "order/order.hpp"
#include "book/order_book.hpp"
#include "matching/engine.hpp"
#include "events/log.hpp"
#include "events/event.hpp"
#include "engine/sharded_engine.hpp"
#include "feed/csv_feed.hpp"

#include <gtest/gtest.h>
#include <thread>
#include <vector>
#include <sstream>
#include <atomic>

using namespace me;

// ---- Stop orders ----
namespace {
Order make_stop(OrderId id, Side side, OrderType type, int64_t price, int64_t qty,
                int64_t stop_price) {
    return Order{id, side, type, Price(price), Quantity(qty), Quantity(qty), 0, 0,
                 Price(stop_price)};
}
size_t count_events(const Engine& e, EventType type) {
    size_t n = 0;
    for (const auto& ev : e.log().events())
        if (ev.type == type) ++n;
    return n;
}
} // namespace

TEST(StopTest, BuyStopTriggersOnTradeAtOrAbove) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    auto stop = e.process(make_stop(2, Side::Buy, OrderType::Stop, 0, 3, 1005));
    EXPECT_TRUE(stop.accepted);
    EXPECT_TRUE(stop.trades.empty());
    EXPECT_EQ(e.stop_order_count(), 1u);
    EXPECT_FALSE(e.book().has_order(2)); // stop waits outside the book

    auto r = e.process(Order{3, Side::Buy, OrderType::Limit, Price(1005), Quantity(2), Quantity(2), 0, 0});
    EXPECT_TRUE(r.accepted);
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[0].qty.value, 2);
    EXPECT_EQ(r.trades[1].qty.value, 3);
    EXPECT_EQ(e.stop_order_count(), 0u);
    EXPECT_EQ(count_events(e, EventType::StopTriggered), 1u);
    EXPECT_FALSE(e.book().best_ask().has_value()); // 5 qty consumed: 2 + 3
}

TEST(StopTest, SellStopTriggersOnTradeAtOrBelow) {
    Engine e;
    e.process(Order{1, Side::Buy, OrderType::Limit, Price(990), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(2, Side::Sell, OrderType::Stop, 0, 2, 990));
    auto r = e.process(Order{3, Side::Sell, OrderType::Limit, Price(990), Quantity(1), Quantity(1), 0, 0});
    ASSERT_EQ(r.trades.size(), 2u); // 1 from the incoming sell, 2 from the triggered stop
    EXPECT_EQ(r.trades[0].qty.value, 1);
    EXPECT_EQ(r.trades[1].qty.value, 2);
    EXPECT_EQ(e.stop_order_count(), 0u);
    ASSERT_TRUE(e.book().best_bid().has_value());
    EXPECT_EQ(e.book().best_bid()->value, 990);
    EXPECT_EQ(e.book().bids.at(Price(990)).total_qty.value, 2); // 5 - 1 - 2
}

TEST(StopTest, BuyStopStaysUntriggeredBelowStopPrice) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(2, Side::Buy, OrderType::Stop, 0, 1, 1010));
    auto r = e.process(Order{3, Side::Buy, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    EXPECT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(e.stop_order_count(), 1u); // trade was at 1000, stop is 1010
}

TEST(StopTest, StopLimitRestsWhenNotCrossing) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(2, Side::Buy, OrderType::StopLimit, 1004, 4, 1005));
    auto r = e.process(Order{3, Side::Buy, OrderType::Limit, Price(1005), Quantity(1), Quantity(1), 0, 0});
    EXPECT_EQ(r.trades.size(), 1u); // trade at 1005 triggers the stop-limit
    EXPECT_EQ(e.stop_order_count(), 0u);
    ASSERT_TRUE(e.book().best_bid().has_value());
    EXPECT_EQ(e.book().best_bid()->value, 1004);
    EXPECT_EQ(e.book().bids.at(Price(1004)).total_qty.value, 4);
}

TEST(StopTest, CancelStopOrder) {
    Engine e;
    e.process(make_stop(1, Side::Buy, OrderType::Stop, 0, 5, 1000));
    EXPECT_TRUE(e.has_order(1));
    EXPECT_TRUE(e.cancel(1));
    EXPECT_EQ(e.stop_order_count(), 0u);
    EXPECT_FALSE(e.cancel(1));
}

TEST(StopTest, InvalidStopPriceRejected) {
    Engine e;
    auto r = e.process(make_stop(1, Side::Buy, OrderType::Stop, 0, 5, 0));
    EXPECT_FALSE(r.accepted);
    EXPECT_EQ(r.reject_reason, "zero or negative stop price");
}

TEST(StopTest, DuplicateStopIdRejected) {
    Engine e;
    e.process(make_stop(1, Side::Buy, OrderType::Stop, 0, 5, 1000));
    auto r = e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 0});
    EXPECT_FALSE(r.accepted);
    EXPECT_EQ(r.reject_reason, "duplicate order id");
}

TEST(StopTest, ReplayAfterStopTrigger) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(2, Side::Buy, OrderType::Stop, 0, 3, 1005));
    e.process(Order{3, Side::Buy, OrderType::Limit, Price(1005), Quantity(2), Quantity(2), 0, 0});
    auto book2 = e.log().replay();
    EXPECT_EQ(book2.order_index.size(), e.book().order_index.size());
    EXPECT_EQ(book2.best_bid(), e.book().best_bid());
    EXPECT_EQ(book2.best_ask(), e.book().best_ask());
}

TEST(StopTest, SerializeRoundTripWithStopEvents) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1005), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(2, Side::Buy, OrderType::Stop, 0, 3, 1005));
    e.process(Order{3, Side::Buy, OrderType::Limit, Price(1005), Quantity(2), Quantity(2), 0, 0});
    auto data = e.log().serialize();
    auto log2 = EventLog::deserialize(data);
    EXPECT_EQ(log2.size(), e.log().size());
    auto b1 = e.log().replay();
    auto b2 = log2.replay();
    EXPECT_EQ(b1.best_bid(), b2.best_bid());
    EXPECT_EQ(b1.best_ask(), b2.best_ask());
    EXPECT_EQ(b1.order_index.size(), b2.order_index.size());
}

// ---- Multi-instrument sharding ----
namespace {
Order make_symbol_order(OrderId id, Side side, OrderType type, int64_t price, int64_t qty,
                        const std::string& symbol, int64_t stop_price = 0) {
    return Order{id, side, type, Price(price), Quantity(qty), Quantity(qty), 0, 0,
                 Price(stop_price), symbol};
}
} // namespace

TEST(ShardedTest, SymbolsAreIsolated) {
    ShardedEngine router;
    router.submit(make_symbol_order(1, Side::Sell, OrderType::Limit, 1000, 5, "AAPL"));
    auto r = router.submit(make_symbol_order(1, Side::Buy, OrderType::Limit, 1000, 5, "MSFT"));
    EXPECT_TRUE(r.trades.empty()); // different books, no cross
    EXPECT_EQ(router.instrument_count(), 2u);
    ASSERT_TRUE(router.best_ask("AAPL").has_value());
    EXPECT_EQ(router.best_ask("AAPL")->value, 1000);
    ASSERT_TRUE(router.best_bid("MSFT").has_value());
    EXPECT_EQ(router.best_bid("MSFT")->value, 1000);
    EXPECT_FALSE(router.best_bid("AAPL").has_value());
    EXPECT_FALSE(router.best_bid("UNKNOWN").has_value());
}

TEST(ShardedTest, SameSymbolMatches) {
    ShardedEngine router;
    router.submit(make_symbol_order(1, Side::Sell, OrderType::Limit, 1000, 5, "AAPL"));
    auto r = router.submit(make_symbol_order(2, Side::Buy, OrderType::Limit, 1000, 5, "AAPL"));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].symbol, "AAPL");
    EXPECT_EQ(r.trades[0].qty.value, 5);
}

TEST(ShardedTest, StopOrdersWorkPerSymbol) {
    ShardedEngine router;
    router.submit(make_symbol_order(1, Side::Sell, OrderType::Limit, 1005, 5, "AAPL"));
    router.submit(make_symbol_order(2, Side::Buy, OrderType::Stop, 0, 3, "AAPL", 1005));
    router.submit(make_symbol_order(3, Side::Buy, OrderType::Limit, 1005, 2, "AAPL"));
    // 2 + 3 = 5, so AAPL ask is gone; MSFT book is independent
    EXPECT_FALSE(router.best_ask("AAPL").has_value());
    EXPECT_TRUE(router.submit(make_symbol_order(1, Side::Buy, OrderType::Limit, 500, 1, "MSFT")).accepted);
    ASSERT_TRUE(router.best_bid("MSFT").has_value());
    EXPECT_EQ(router.best_bid("MSFT")->value, 500);
}

TEST(ShardedTest, ConcurrentSubmissionsAcrossSymbols) {
    ShardedEngine router;
    const int per_symbol = 100;
    const std::vector<std::string> syms = {"AAPL", "MSFT", "GOOG"};
    std::vector<std::thread> threads;
    std::atomic<int> trade_count{0};
    for (const auto& sym : syms) {
        threads.emplace_back([&router, &sym, &trade_count, per_symbol]() {
            for (int i = 0; i < per_symbol; i++)
                router.submit(make_symbol_order(static_cast<OrderId>(i + 1), Side::Sell,
                                                OrderType::Limit, 1000, 1, sym));
            for (int i = 0; i < per_symbol; i++) {
                auto r = router.submit(make_symbol_order(static_cast<OrderId>(1000 + i + 1),
                                                         Side::Buy, OrderType::Limit, 1000, 1, sym));
                trade_count += static_cast<int>(r.trades.size());
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(router.instrument_count(), syms.size());
    EXPECT_EQ(trade_count.load(), per_symbol * static_cast<int>(syms.size()));
}

// ---- Market-data feed ----
TEST(FeedTest, ParsesAllFields) {
    std::istringstream in("AAPL,buy,stoplimit,1005,10,1010,77\n");
    CsvFeed feed(in);
    Order o;
    ASSERT_TRUE(feed.next(o));
    EXPECT_EQ(o.symbol, "AAPL");
    EXPECT_EQ(o.side, Side::Buy);
    EXPECT_EQ(o.type, OrderType::StopLimit);
    EXPECT_EQ(o.price.value, 1005);
    EXPECT_EQ(o.qty.value, 10);
    EXPECT_EQ(o.stop_price.value, 1010);
    EXPECT_EQ(o.id, 77u);
    EXPECT_FALSE(feed.next(o));
}

TEST(FeedTest, SkipsHeaderCommentsAndBadLines) {
    std::istringstream in(
        "symbol,side,type,price,qty,stop_price,id\n"
        "# comment\n"
        "\n"
        "bad,line\n"
        "MSFT,sell,limit,500,4,,9\n");
    CsvFeed feed(in);
    Order o;
    ASSERT_TRUE(feed.next(o));
    EXPECT_EQ(o.symbol, "MSFT");
    EXPECT_EQ(o.id, 9u);
    EXPECT_EQ(feed.skipped(), 1u);
    EXPECT_FALSE(feed.last_error().empty());

    std::istringstream auto_ids("AAPL,buy,market,0,3\nAAPL,buy,limit,100,2\n");
    CsvFeed feed2(auto_ids);
    ASSERT_TRUE(feed2.next(o));
    EXPECT_EQ(o.type, OrderType::Market);
    EXPECT_EQ(o.id, 1u);
    ASSERT_TRUE(feed2.next(o));
    EXPECT_EQ(o.id, 2u);
}

TEST(FeedTest, RoutesFeedToShardedEngine) {
    std::istringstream in(
        "AAPL,sell,limit,1000,10,,1\n"
        "MSFT,sell,limit,500,4,,2\n"
        "AAPL,buy,limit,1000,6,,3\n"
        "MSFT,buy,limit,495,2,,4\n"
        "MSFT,buy,stop,0,2,490,5\n"
        "MSFT,sell,limit,495,2,,6\n");
    CsvFeed feed(in);
    ShardedEngine router;
    Order o;
    size_t trade_qty = 0;
    while (feed.next(o)) {
        auto r = router.submit(o);
        for (const auto& t : r.trades) trade_qty += static_cast<size_t>(t.qty.value);
    }
    EXPECT_EQ(trade_qty, 10u); // 6 AAPL + 2 MSFT limit + 2 MSFT stop
    EXPECT_EQ(router.instrument_count(), 2u);
    ASSERT_TRUE(router.best_ask("AAPL").has_value());
    EXPECT_EQ(router.best_ask("AAPL")->value, 1000);
}

// ---- Symbol limit ----
TEST(SymbolTest, RejectsLongSymbol) {
    EXPECT_EQ(sizeof(Symbol), static_cast<size_t>(16));
    EXPECT_EQ(Symbol("ABCDEFGHIJKLMNOP").size(), static_cast<size_t>(16));
    EXPECT_THROW((void)Symbol("ABCDEFGHIJKLMNOPQ"), std::invalid_argument);
    Order o;
    EXPECT_THROW(o.symbol = std::string(17, 'X'), std::invalid_argument);
    EXPECT_EQ(o.symbol, "DEFAULT");
}

TEST(SymbolTest, CsvFeedSkipsLongSymbolLines) {
    std::istringstream in(
        "ABCDEFGHIJKLMNOPQ,buy,limit,100,1\n"
        "ABCDEFGHIJKLMNOPR,buy,limit,100,1\n"
        "AAPL,buy,limit,100,2,,5\n");
    CsvFeed feed(in);
    Order o;
    ASSERT_TRUE(feed.next(o));
    EXPECT_EQ(o.symbol, "AAPL");
    EXPECT_EQ(o.id, 5u);
    EXPECT_EQ(feed.skipped(), 2u);
    EXPECT_NE(feed.last_error().find("longer than 16"), std::string::npos);
    EXPECT_FALSE(feed.next(o));
}

TEST(ShardedTest, LongSymbolsCannotCollideIntoOneShard) {
    ShardedEngine router;
    // Same 16-byte prefix, different 17th byte: both must be rejected, not merged.
    const std::string a = "ABCDEFGHIJKLMNOP1";
    const std::string b = "ABCDEFGHIJKLMNOP2";
    EXPECT_THROW((void)Symbol(a), std::invalid_argument);
    EXPECT_THROW((void)Symbol(b), std::invalid_argument);
    EXPECT_THROW(router.submit(make_symbol_order(1, Side::Buy, OrderType::Limit, 100, 1, a)),
                 std::invalid_argument);
    EXPECT_THROW(router.submit(make_symbol_order(2, Side::Buy, OrderType::Limit, 100, 1, b)),
                 std::invalid_argument);
    EXPECT_THROW(router.best_bid(a), std::invalid_argument);
    EXPECT_THROW(router.best_ask(b), std::invalid_argument);
    EXPECT_EQ(router.instrument_count(), 0u);
    // The 16-byte name is a separate valid instrument.
    router.submit(make_symbol_order(3, Side::Buy, OrderType::Limit, 100, 1, "ABCDEFGHIJKLMNOP"));
    EXPECT_EQ(router.instrument_count(), 1u);
    EXPECT_TRUE(router.best_bid("ABCDEFGHIJKLMNOP").has_value());
}

// ---- Quote triggers, stop replace, compaction and self-trade prevention ----
TEST(StopTest, BuyStopTriggersOnAskQuoteRise) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    e.process(Order{2, Side::Sell, OrderType::Limit, Price(1010), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(3, Side::Buy, OrderType::Stop, 0, 2, 1005));
    EXPECT_EQ(e.stop_order_count(), 1u);

    // Trade at 1000 does not touch the stop, but it removes the best ask,
    // so the new best ask (1010) is at or above the stop (1005).
    auto r = e.process(Order{4, Side::Buy, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[0].price.value, 1000);
    EXPECT_EQ(r.trades[1].price.value, 1010);
    EXPECT_EQ(r.trades[1].qty.value, 2);
    EXPECT_EQ(e.stop_order_count(), 0u);
}

TEST(StopTest, SellStopTriggersOnBidQuoteFall) {
    Engine e;
    e.process(Order{1, Side::Buy, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(990), Quantity(5), Quantity(5), 0, 0});
    e.process(make_stop(3, Side::Sell, OrderType::Stop, 0, 2, 995));
    EXPECT_EQ(e.stop_order_count(), 1u);

    // Trade at 1000 does not touch the sell stop, but it removes the best bid,
    // so the new best bid (990) is at or below the stop (995).
    auto r = e.process(Order{4, Side::Sell, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[0].price.value, 1000);
    EXPECT_EQ(r.trades[1].price.value, 990);
    EXPECT_EQ(r.trades[1].qty.value, 2);
    EXPECT_EQ(e.stop_order_count(), 0u);
}

TEST(StopTest, ReplaceStopOrder) {
    Engine e;
    e.process(make_stop(1, Side::Buy, OrderType::StopLimit, 1004, 4, 1005));
    EXPECT_TRUE(e.replace(1, Price(1003), Quantity(6)));
    EXPECT_TRUE(e.has_order(1));
    EXPECT_EQ(e.stop_order_count(), 1u);
    EXPECT_EQ(count_events(e, EventType::OrderReplaced), 1u);

    // Quote at 1005 triggers the stop-limit; it rests at the new price and qty.
    e.process(Order{2, Side::Sell, OrderType::Limit, Price(1005), Quantity(1), Quantity(1), 0, 0});
    EXPECT_EQ(e.stop_order_count(), 0u);
    ASSERT_TRUE(e.book().best_bid().has_value());
    EXPECT_EQ(e.book().best_bid()->value, 1003);
    EXPECT_EQ(e.book().bids.at(Price(1003)).total_qty.value, 6);

    EXPECT_FALSE(e.replace(999, Price(1000), Quantity(1)));
}

TEST(LogTest, CompactKeepsBookStateAndShrinksLog) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(10), Quantity(10), 0, 0});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(4), Quantity(4), 0, 0});
    e.process(Order{3, Side::Buy, OrderType::Limit, Price(990), Quantity(3), Quantity(3), 0, 0});
    e.process(Order{4, Side::Sell, OrderType::Limit, Price(1010), Quantity(3), Quantity(3), 0, 0});
    e.process(make_stop(5, Side::Sell, OrderType::Stop, 0, 2, 980));
    const size_t before = e.log().size();

    e.compact_log();
    EXPECT_LT(e.log().size(), before);
    EXPECT_EQ(e.log().size(), 4u); // 3 resting orders + 1 waiting stop

    auto replayed = e.log().replay();
    EXPECT_EQ(replayed.order_index.size(), e.book().order_index.size());
    EXPECT_EQ(replayed.best_bid(), e.book().best_bid());
    EXPECT_EQ(replayed.best_ask(), e.book().best_ask());
    ASSERT_EQ(replayed.order_index.size(), 3u);
    EXPECT_EQ(replayed.asks.at(Price(1000)).total_qty.value, 6);

    auto reloaded = EventLog::deserialize(e.log().serialize());
    auto replayed2 = reloaded.replay();
    EXPECT_EQ(replayed2.order_index.size(), e.book().order_index.size());
    EXPECT_EQ(replayed2.best_bid(), e.book().best_bid());
    EXPECT_EQ(replayed2.best_ask(), e.book().best_ask());

    // New events after compaction still replay correctly.
    e.process(Order{6, Side::Buy, OrderType::Limit, Price(1000), Quantity(1), Quantity(1), 0, 0});
    auto replayed3 = e.log().replay();
    EXPECT_EQ(replayed3.asks.at(Price(1000)).total_qty.value, 5);
}

TEST(EngineTest, SelfTradeCancelResting) {
    Engine e;
    e.set_self_trade_policy(SelfTradePolicy::CancelResting);
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 7});
    auto r = e.process(Order{2, Side::Buy, OrderType::Market, Price(0), Quantity(3), Quantity(3), 0, 7});
    EXPECT_TRUE(r.accepted);
    EXPECT_TRUE(r.trades.empty());
    EXPECT_FALSE(e.book().has_order(1));
    EXPECT_FALSE(e.book().has_order(2));
    EXPECT_FALSE(e.book().best_ask().has_value());
    EXPECT_EQ(count_events(e, EventType::OrderCancelled), 2u); // resting self order + market remainder
}

TEST(EngineTest, SelfTradeRejectIncoming) {
    Engine e;
    e.set_self_trade_policy(SelfTradePolicy::RejectIncoming);
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 7});
    auto r = e.process(Order{2, Side::Buy, OrderType::Limit, Price(1000), Quantity(3), Quantity(3), 0, 7});
    EXPECT_FALSE(r.accepted);
    EXPECT_EQ(r.reject_reason, "self-trade prevented");
    EXPECT_TRUE(r.trades.empty());
    EXPECT_TRUE(e.book().has_order(1));
    EXPECT_FALSE(e.book().has_order(2));
    EXPECT_EQ(count_events(e, EventType::OrderRejected), 1u);

    // A different account can still match the resting order.
    auto r2 = e.process(Order{3, Side::Buy, OrderType::Limit, Price(1000), Quantity(2), Quantity(2), 0, 8});
    EXPECT_TRUE(r2.accepted);
    ASSERT_EQ(r2.trades.size(), 1u);
    EXPECT_EQ(r2.trades[0].qty.value, 2);
}

// ---- Bug 1: replay matches live book with CancelResting ----
TEST(EngineTest, SelfTradeCancelRestingReplayMatches) {
    Engine e;
    e.set_self_trade_policy(SelfTradePolicy::CancelResting);
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 7});
    auto r = e.process(Order{2, Side::Buy, OrderType::Market, Price(0), Quantity(3), Quantity(3), 0, 7});
    EXPECT_TRUE(r.accepted);
    auto b1 = e.book();
    auto b2 = e.log().replay();
    EXPECT_EQ(b1.order_index.size(), b2.order_index.size());
    EXPECT_EQ(b1.best_bid(), b2.best_bid());
    EXPECT_EQ(b1.best_ask(), b2.best_ask());
}

// ---- Bug 2: all stops hit by same trade prices fire ----
TEST(StopTest, AllStopsHitBySameTradeFire) {
    Engine e;
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1010), Quantity(20), Quantity(20), 0, 0});
    e.process(make_stop(2, Side::Buy, OrderType::Stop, 0, 3, 1005));
    e.process(make_stop(3, Side::Buy, OrderType::Stop, 0, 2, 1005));
    auto r = e.process(Order{4, Side::Buy, OrderType::Limit, Price(1010), Quantity(5), Quantity(5), 0, 0});
    EXPECT_EQ(r.trades.size(), 3u);
    EXPECT_EQ(e.stop_order_count(), 0u);
    EXPECT_EQ(count_events(e, EventType::StopTriggered), 2u);
}

// ---- Bug 3: replace self-trading rejected leaves old order in place ----
TEST(EngineTest, ReplaceRejectIncomingLeavesOrderInPlace) {
    Engine e;
    e.set_self_trade_policy(SelfTradePolicy::RejectIncoming);
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 7});
    e.process(Order{2, Side::Buy, OrderType::Limit, Price(990), Quantity(3), Quantity(3), 0, 7});
    EXPECT_FALSE(e.replace(2, Price(1005), Quantity(3)));
    EXPECT_TRUE(e.book().has_order(2));
    auto o = e.book().find_order(2);
    ASSERT_TRUE(o.has_value());
    EXPECT_EQ(o->price.value, 990);
    EXPECT_EQ(count_events(e, EventType::OrderRejected), 1u);
}

// ---- Bug 4: CancelResting only cancels reached orders ----
TEST(EngineTest, CancelRestingOnlyCancelsReached) {
    Engine e;
    e.set_self_trade_policy(SelfTradePolicy::CancelResting);
    e.process(Order{1, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 2});
    e.process(Order{2, Side::Sell, OrderType::Limit, Price(1000), Quantity(5), Quantity(5), 0, 7});
    auto r = e.process(Order{3, Side::Buy, OrderType::Market, Price(0), Quantity(5), Quantity(5), 0, 7});
    EXPECT_TRUE(r.accepted);
    EXPECT_FALSE(e.book().has_order(1));
    EXPECT_TRUE(e.book().has_order(2));
    EXPECT_EQ(count_events(e, EventType::OrderCancelled), 0u);
}

// ---- Bug 5: event log throws on short data ----
TEST(EventTest, DeserializeThrowsOnShortData) {
    std::vector<uint8_t> data;
    EXPECT_THROW(EventLog::deserialize(data), std::runtime_error);
}
