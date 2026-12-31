#pragma once
#include "matching/engine.hpp"
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace me {

// Multi-instrument router. Each symbol gets its own book and its own lock,
// so instruments run independently and orders for one symbol keep FIFO order.
class ShardedEngine {
public:
    Engine::ProcessResult submit(const Order& order);

    size_t instrument_count() const;
    std::vector<std::string> symbols() const;

    // Thread-safe snapshots for one instrument.
    std::optional<Price> best_bid(std::string_view symbol) const;
    std::optional<Price> best_ask(std::string_view symbol) const;

private:
    struct Shard {
        mutable std::mutex mtx;
        Engine engine;
    };

    Shard& shard_for(const Symbol& symbol);
    Shard* find_shard(const Symbol& symbol) const;

    mutable std::mutex map_mtx_;
    std::unordered_map<Symbol, std::unique_ptr<Shard>> shards_;
};

} // namespace me
