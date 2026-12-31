# matching-engine

[![CI](https://github.com/Akinmoldun/matching-engine/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Akinmoldun/matching-engine/actions/workflows/ci.yml)

A price-time priority limit order book and matching engine written in C++17. It handles limit, market, stop and stop-limit orders, records every state change in an append-only event log, rebuilds book state by replay, and runs many instruments in parallel with one book per symbol.

This is the trading-side sibling of my [LedgerX](https://github.com/Akinmoldun/LedgerX) project. LedgerX moves and records money. This engine matches orders and records fills.

## Where this comes from: the LedgerX link

I built [LedgerX](https://github.com/Akinmoldun/LedgerX) first: a double-entry financial ledger API in Java with deterministic locking, an append-only event log and explicit design decisions in `DECISIONS.md`. Several ideas from that project are reused here:

| Idea | In LedgerX | In this engine |
|---|---|---|
| Exact money | `amountMinor` as `long` plus an ISO-4217 currency code; no floating point in money paths | `Money` uses `int64_t` minor units plus a 3-letter currency code; `Price` and `Quantity` are integer ticks |
| Append-only history | `ledger_events` and `audit_log` store every change | `EventLog` stores accepted, rejected, cancelled, replaced, triggered and trade events |
| State from history | Audit and reconciliation read the event history | `EventLog::replay()` rebuilds the order book from the log |
| Documented trade-offs | `DECISIONS.md` and README trade-off section | Design decisions below, plus a simple architecture |
| Safe arithmetic | Database constraints and checked operations | `checked_mul` detects overflow with a portable fallback |

The engine does not depend on LedgerX. It applies the same mindset to a different problem: keep money exact, keep a full audit trail, and make choices explicit.

## Features

- **Price-time priority matching**: best price first, FIFO inside a price level.
- **Order types**: limit, market, stop (stop-market) and stop-limit.
- **Order lifecycle**: process, cancel, replace. Replace cancels and re-adds, so the order keeps its ID but loses time priority. Replace also works on waiting stop orders.
- **Event log**: append, serialize, deserialize, replay. Each event has a monotonic sequence number. `compact_log()` rewrites the log as one accept per resting or waiting order.
- **Self-trade prevention**: an opt-in `Engine` policy (`Allow`, `CancelResting`, `RejectIncoming`) acts on non-zero `account_id` values.
- **Multi-instrument sharding**: `ShardedEngine` routes each order to the book for its symbol. Each instrument has its own book and its own lock.
- **Text market-data feed**: `CsvFeed` reads order messages from a CSV stream and routes them into the sharded engine.
- **Thread-safe input queue**: `ThreadSafeQueue` lets producer threads hand orders to the engine.
- **Strict warnings**: GCC and Clang build with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion`; MSVC builds with `/W4 /permissive- /utf-8`.
- **CI**: GitHub Actions builds and runs `ctest` in Release on Linux and Windows.

## Project layout

```text
include/
  money/money.hpp        Money, Price, Quantity, checked_mul
  order/order.hpp        Order, Trade, Symbol, Side, OrderType
  book/price_level.hpp   PriceLevel (FIFO deque, total qty)
  book/order_book.hpp    OrderBook (price maps + order index)
  matching/engine.hpp    match_order, valid_order, Engine (lifecycle, stops, events)
  events/event.hpp       Event types and payloads
  events/log.hpp         EventLog (append, replay, serialize)
  gateway/queue.hpp      ThreadSafeQueue
  engine/sharded_engine.hpp  ShardedEngine (one book per symbol)
  feed/csv_feed.hpp      CsvFeed (CSV market-data feed adapter)
src/                     implementations of the headers above + main.cpp (CLI)
tests/*.cpp              87 GoogleTest cases
benches/bench_main.cpp   Google Benchmark cases
data/sample_feed.csv     sample feed file for the CLI
CMakeLists.txt           build, tests, benchmarks, warning flags
.github/workflows/ci.yml Linux + Windows Release CI
```

## Build, test and benchmark

You need CMake 3.20+ and a C++17 compiler. CMake downloads GoogleTest and Google Benchmark with `FetchContent`.

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/matching_engine_bench
```

The default build type is Release. On a multi-config generator, such as Visual Studio, pass `--config Release` to the build and `-C Release` to `ctest`.

## Using the CLI

```bash
# Built-in demo
./build/matching_engine_main

# Simple single-instrument CSV: side,price,qty[,id]
./build/matching_engine_main --orders orders.csv

# Market-data feed with symbols and stop orders
./build/matching_engine_main --feed data/sample_feed.csv
```

### Feed format

One order per line:

```text
symbol,side,type,price,qty[,stop_price][,id]
```

- `side`: `buy` or `sell`
- `type`: `limit`, `market`, `stop`, `stoplimit` (also `stop-limit`)
- `price`, `qty`, `stop_price`: integer ticks
- `symbol`: up to 16 bytes. Longer symbols are skipped and counted as bad lines.
- `id`: optional. If missing, the feed assigns the next ID.
- Blank lines, lines starting with `#`, and a header line starting with `symbol,` are skipped.
- Bad lines are skipped and counted. The CLI prints a summary when a file contains bad lines.

## Matching rules

- **Price-time priority**: an incoming order matches the best opposite price first. Inside one price level, older orders match first.
- **Trade price**: the resting order's price.
- **Limit order**: matches while the opposite best price crosses its limit. A remainder rests in the book.
- **Market order**: matches at any price. A remainder is cancelled and logged as `OrderCancelled`.
- **Stop order** (stop-market): waits outside the book until it triggers. A buy stop triggers when a trade prints at or above its stop price, or when the best ask is at or above its stop price. A sell stop triggers when a trade prints at or below its stop price, or when the best bid is at or below its stop price. It then becomes a market order and matches.
- **Stop-limit order**: uses the same trigger rule, then becomes a limit order at its limit price.
- **Stop cascade**: when a triggered stop order causes new trades, those trades can trigger more stops. The engine drains this queue until no stop is left to trigger.
- **Untriggered stops** stay out of the order book. You can cancel or replace them. Replace gives the stop order a new limit price, quantity and timestamp; the stop price stays the same.
- **Stop trigger timing**: quote triggers are checked after an order is processed or replaced. Placing a stop order does not trigger it by itself, even when the quote already touches the stop price. A later trade or order event will trigger it.
- **Self-trades** are allowed by default. Set `SelfTradePolicy::CancelResting` to cancel resting orders with the same non-zero account, or `SelfTradePolicy::RejectIncoming` to reject the incoming order with reason `self-trade prevented`. Account `0` means no account and never triggers self-trade prevention.
- **Duplicate IDs** are rejected while the order is resting or waiting as a stop.

## Event log and replay

Every accepted operation writes events in order: `OrderAccepted`, `TradeExecuted`, `OrderCancelled`, `OrderReplaced`, `StopTriggered` and `OrderRejected`. Trade events carry the fill price, quantity and both order IDs.

`EventLog::replay()` starts from an empty book and re-applies accepted orders, triggered stops and cancels. This rebuilds the order book state. Untriggered stop orders are not part of the replayed book because they were never in the book.

The log can be serialized to bytes and loaded back. Replay of a loaded log gives the same book.

`Engine::compact_log()` replaces the log with one `OrderAccepted` event per resting book order and per waiting stop order, in timestamp order. Replay of the compacted log gives the same book and the same remaining quantities. Older trade and cancel events are removed, so trade history is not kept after compaction.

## Multi-instrument sharding

`ShardedEngine` keeps one `Engine` per symbol:

```cpp
ShardedEngine router;
router.submit(order);          // routes by order.symbol
router.best_bid("AAPL");
router.best_ask("AAPL");
router.instrument_count();
```

- Each symbol has its own lock and its own thread-safe book, so different symbols do not block each other.
- Orders for the same symbol use the same shard and keep FIFO order.
- The map of symbols is locked only to find or create a shard.
- The shard map is keyed by `Symbol`, so routing compares a fixed 16-byte value and does not allocate.

## Market-data feed

`CsvFeed` is a text feed adapter. It turns CSV lines from any `std::istream` (a file or stdin) into `Order` messages. The CLI `--feed` mode pipes them into a `ShardedEngine` and prints trades and final top-of-book per symbol. See `data/sample_feed.csv`.

This is a file or stream adapter, not a live exchange protocol. Binary exchange protocols such as ITCH, OUCH or FIX are listed under future work.

## Design decisions and trade-offs

- **Money as integer minor units**: `Price` and `Quantity` hold `int64_t` ticks. No floating point touches money. `checked_mul` is provided as a helper for callers and returns `std::nullopt` on overflow, but the engine itself does not multiply prices or quantities, so it is not on the matching hot path. GCC and Clang use `__int128`; MSVC uses a portable bounds check.
- **Inline fixed-size symbol**: `Order` and `Trade` store a `Symbol` with a 16-byte zero-padded buffer, not a `std::string`. Copying an order or trade is a plain 16-byte copy with no allocation or string bookkeeping. `ShardedEngine` keys its shard map by `Symbol`, so routing stays per symbol. Symbols longer than 16 bytes throw `std::invalid_argument` instead of being truncated; `CsvFeed` skips such lines and counts them.
- **Quote triggers use the top of book**: a buy stop fires on `best_ask >= stop_price`, and a sell stop fires on `best_bid <= stop_price`. The trigger is evaluated after order processing and replace, not when the stop is placed. This prevents a stop from firing on the same book state that existed when it arrived, but it also means a stop placed while the quote is already through its price waits for the next event.
- **Self-trade prevention is opt-in**: the default is `Allow`, which keeps the old behavior. `CancelResting` logs an `OrderCancelled` for each same-account resting order it removes, so replay stays correct. `RejectIncoming` checks incoming non-stop orders and logs `OrderRejected`; orders created by a stop trigger skip that check, but `CancelResting` still applies to them.
- **Compaction drops history**: `compact_log()` keeps only current state, not the path that built it. The cost is loss of old trade and cancel events; the benefit is a smaller log.
- **One single-threaded engine per instrument, sharded by symbol**: a single-threaded book is simple and fast. Cross-instrument parallelism comes from sharding, not from locks inside the book. The cost is one lock per shard on `submit` and no cross-instrument atomic snapshot.
- **Event log as the source of truth**: replay gives audit and recovery. The cost is memory for the log, which grows with every event. Snapshots would be the next step for long-running books.
- **Replace = cancel + re-add**: keeps one ID but loses time priority. This is simple and matches the common exchange rule.
- **Stop orders held outside the book**: stops do not add liquidity until triggered. Untriggered stops are not rebuilt by `replay()`, only the book is.
- **Market remainder cancelled**: a market order never rests. The cancel is logged so the log shows where the quantity went.
- **Note on quantity**: a partially filled limit order that rests keeps `original_qty` equal to the full incoming quantity. Its `qty` is the remainder. This keeps audit data complete.

## Benchmarks

Benchmark times include setup time (order construction and insertion into the book where applicable).

Release build on a shared 2-core VM. Times vary between runs on this VM, so each row gives the range seen across several runs. Run `matching_engine_bench` to reproduce.

| Benchmark | Time |
|---|---|
| Add order (empty book) | ~230-260 ns |
| Match one order (single trade) | ~285-305 ns |
| Process 1,000 orders | ~0.8-1.3 ms (~0.8-1.25M orders/sec) |
| Process 10,000 orders | ~6.9-10.0 ms (~1.0-1.45M orders/sec) |
| Cancel order | ~275-290 ns |

Orders and trades used to carry a `std::string symbol`, which made every copy in the matching hot path copy a 32-byte string object with small-string bookkeeping. `Symbol` is a 16-byte inline array, so `Order` shrunk from 96 to 80 bytes and `Trade` from 72 to 56 bytes. On the same VM, `BM_MatchOne` dropped from about 400 ns to about 290 ns, and `BM_ProcessN/10000` dropped from about 9.8 ms to about 7-10 ms. `BM_AddOrder` stayed about the same because the old symbol already fit in small-string storage.

## Tests and CI

- `ctest` runs one GoogleTest binary with 87 test cases: money, checked multiply, book, matching, lifecycle, event log, replay, stop orders, quote triggers, stop replace, log compaction, self-trade prevention, sharding, symbol limits, feed parsing, concurrency and randomized invariants.
- GitHub Actions runs the same build and `ctest` in Release on `ubuntu-latest` and `windows-latest` for pushes to `main` and pull requests.

## Known limits and next steps

- Live exchange feed protocols (ITCH, OUCH, FIX) are not included yet. `CsvFeed` is a text adapter.
- Symbols are limited to 16 bytes. Longer names throw `std::invalid_argument` in the library; `CsvFeed` skips those lines.
- Stop orders trigger on trade price and top-of-book quote touches, but not on deeper book levels or on cancel-driven quote changes.
- No iceberg, trailing or pegged orders.
- `RejectIncoming` self-trade prevention does not apply to orders created by a stop trigger. `CancelResting` does apply.
- Shards live in one process. Cross-process distribution and order-book market data publishing are future work.
