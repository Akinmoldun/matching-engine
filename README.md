# matching-engine

A price-time priority limit order book in C++.

## What it does

Matches buy and sell limit/market orders by price-time priority. Records an event log that can be replayed to rebuild book state. Uses integer minor units for money (LedgerX style) to avoid floating point.

## How to run

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build
./build/matching_engine_bench
./build/matching_engine_main
./build/matching_engine_main --orders orders.csv
```

## Architecture

- `money/`: Price, Quantity, Money value types (int64 ticks).
- `order/`: Order, Trade.
- `book/`: PriceLevel, OrderBook (std::map price levels, unordered_map index).
- `matching/`: match_order, Engine (validation, lifecycle, events).
- `events/`: Event, EventLog (append, replay, serialize).
- `gateway/`: ThreadSafeQueue for concurrent input.

## Design decisions

- Why price-time priority: standard exchange matching rule.
- Why single-threaded engine: simpler and faster for one instrument; input queue for producers.
- Why integer minor units: exact money, no floating point (LedgerX style).
- Why event log and replay: audit and recovery; replay reconstructs state.

Trade-off: single-threaded engine cannot scale across instruments in one process; sharding is future work.

## Benchmarks

Release build numbers (2 cores, ~3.3 GHz):

| Benchmark | Time |
|---|---|
| Add order (empty book) | 236 ns |
| Match one order (single trade) | 303 ns |
| Process 1000 orders | 632 us (~1.6M orders/sec) |
| Process 10000 orders | 5.5 ms (~1.8M orders/sec) |
| Cancel order | 259 ns |

Run `matching_engine_bench` for throughput and latency numbers.

## Tests

`ctest` runs GoogleTest suite (money, book, matching, lifecycle, events, concurrency, randomized).

## Future work

Multi-instrument sharding, real market data feed, stop orders.
