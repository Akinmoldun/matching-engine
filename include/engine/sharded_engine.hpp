#pragma once
#include "matching/engine.hpp"
#include <memory>
#include <mutex>
#include <string>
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
    std::optional<Price> best_bid(const std::string& symbol) const;
    std::optional<Price> best_ask(const std::string& symbol) const;

private:
    struct Shard {
        mutable std::mutex mtx;
        Engine engine;
    };

    Shard& shard_for(const std::string& symbol);
    Shard* find_shard(const std::string& symbol) const;

    mutable std::mutex map_mtx_;
    std::unordered_map<std::string, std::unique_ptr<Shard>> shards_;
};

} // namespace me
