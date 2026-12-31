#include "engine/sharded_engine.hpp"

namespace me {

ShardedEngine::Shard& ShardedEngine::shard_for(const Symbol& symbol) {
    std::lock_guard<std::mutex> lock(map_mtx_);
    auto it = shards_.find(symbol);
    if (it == shards_.end()) {
        auto shard = std::make_unique<Shard>();
        Shard* raw = shard.get();
        shards_.emplace(symbol, std::move(shard));
        return *raw;
    }
    return *it->second;
}

ShardedEngine::Shard* ShardedEngine::find_shard(const Symbol& symbol) const {
    std::lock_guard<std::mutex> lock(map_mtx_);
    auto it = shards_.find(symbol);
    return it == shards_.end() ? nullptr : it->second.get();
}

Engine::ProcessResult ShardedEngine::submit(const Order& order) {
    Shard& shard = shard_for(order.symbol);
    std::lock_guard<std::mutex> lock(shard.mtx);
    return shard.engine.process(order);
}

size_t ShardedEngine::instrument_count() const {
    std::lock_guard<std::mutex> lock(map_mtx_);
    return shards_.size();
}

std::vector<std::string> ShardedEngine::symbols() const {
    std::lock_guard<std::mutex> lock(map_mtx_);
    std::vector<std::string> out;
    out.reserve(shards_.size());
    for (const auto& entry : shards_) out.push_back(entry.first.str());
    return out;
}

std::optional<Price> ShardedEngine::best_bid(std::string_view symbol) const {
    Shard* shard = find_shard(Symbol(symbol));
    if (!shard) return std::nullopt;
    std::lock_guard<std::mutex> lock(shard->mtx);
    return shard->engine.book().best_bid();
}

std::optional<Price> ShardedEngine::best_ask(std::string_view symbol) const {
    Shard* shard = find_shard(Symbol(symbol));
    if (!shard) return std::nullopt;
    std::lock_guard<std::mutex> lock(shard->mtx);
    return shard->engine.book().best_ask();
}

} // namespace me
