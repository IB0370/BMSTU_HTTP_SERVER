#include "sharded_storage.h"

#include <algorithm>
#include <utility>

ShardedStorage::ShardedStorage(std::size_t shard_count) {
    if (shard_count == 0) {
        shard_count = 1;
    }
    shards_.reserve(shard_count);
    for (std::size_t i = 0; i < shard_count; ++i) {
        shards_.push_back(std::make_unique<Shard>());
    }
}

ShardedStorage::Shard& ShardedStorage::shard_for(std::uint64_t id) const {
    return *shards_[id % shards_.size()];
}

Item ShardedStorage::create(std::string name, std::int64_t value) {
    const std::uint64_t id = next_id_.fetch_add(1);
    Item item{id, std::move(name), value, 1};
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    sh.items[id] = item;
    return item;
}

std::optional<Item> ShardedStorage::get(std::uint64_t id) const {
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    const auto it = sh.items.find(id);
    if (it == sh.items.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<Item> ShardedStorage::list(std::size_t offset, std::size_t limit) const {
    std::vector<Item> all;
    for (const auto& shp : shards_) {
        Shard& sh = *shp;
        std::lock_guard<std::mutex> lk(sh.m);
        for (const auto& kv : sh.items) {
            all.push_back(kv.second);
        }
    }
    std::sort(all.begin(), all.end(), [](const Item& a, const Item& b) { return a.id < b.id; });

    std::vector<Item> result;
    if (offset >= all.size() || limit == 0) {
        return result;
    }
    const std::size_t count = std::min(limit, all.size() - offset);
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        result.push_back(std::move(all[offset + i]));
    }
    return result;
}

Result ShardedStorage::replace(std::uint64_t id, std::string name, std::int64_t value,
                               std::optional<std::uint64_t> expected_version) {
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    auto it = sh.items.find(id);
    if (it == sh.items.end()) {
        return {Status::NotFound, {}};
    }
    if (expected_version && *expected_version != it->second.version) {
        return {Status::VersionConflict, {}};
    }
    it->second.name = std::move(name);
    it->second.value = value;
    ++it->second.version;
    return {Status::Ok, it->second};
}

Result ShardedStorage::patch(std::uint64_t id, std::optional<std::string> name,
                             std::optional<std::int64_t> value,
                             std::optional<std::uint64_t> expected_version) {
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    auto it = sh.items.find(id);
    if (it == sh.items.end()) {
        return {Status::NotFound, {}};
    }
    if (expected_version && *expected_version != it->second.version) {
        return {Status::VersionConflict, {}};
    }
    if (!name && !value) {
        return {Status::Ok, it->second};
    }
    if (name) {
        it->second.name = std::move(*name);
    }
    if (value) {
        it->second.value = *value;
    }
    ++it->second.version;
    return {Status::Ok, it->second};
}

bool ShardedStorage::remove(std::uint64_t id) {
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    return sh.items.erase(id) > 0;
}

Result ShardedStorage::increment(std::uint64_t id, std::int64_t delta) {
    Shard& sh = shard_for(id);
    std::lock_guard<std::mutex> lk(sh.m);
    auto it = sh.items.find(id);
    if (it == sh.items.end()) {
        return {Status::NotFound, {}};
    }
    it->second.value += delta;
    ++it->second.version;
    return {Status::Ok, it->second};
}
