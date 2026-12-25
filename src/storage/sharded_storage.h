#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "storage.h"

// Хранилище, разбитое на несколько независимых частей (шардов).
// У каждого шарда свой мьютекс, поэтому потоки, работающие с разными
// объектами, не ждут друг друга.
class ShardedStorage final : public IStorage {
   public:
    explicit ShardedStorage(std::size_t shard_count = 16);

    Item create(std::string name, std::int64_t value) override;
    std::optional<Item> get(std::uint64_t id) const override;
    std::vector<Item> list(std::size_t offset, std::size_t limit) const override;
    Result replace(std::uint64_t id, std::string name, std::int64_t value,
                   std::optional<std::uint64_t> expected_version) override;
    Result patch(std::uint64_t id, std::optional<std::string> name,
                 std::optional<std::int64_t> value,
                 std::optional<std::uint64_t> expected_version) override;
    bool remove(std::uint64_t id) override;
    Result increment(std::uint64_t id, std::int64_t delta) override;

   private:
    struct Shard {
        std::mutex m;
        std::map<std::uint64_t, Item> items;
    };

    Shard& shard_for(std::uint64_t id) const;

    std::vector<std::unique_ptr<Shard>> shards_;
    std::atomic<std::uint64_t> next_id_{1};
};
