#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "storage.h"

// Хранилище в оперативной памяти с одним общим мьютексом.
// Все операции идут через один замок: просто и точно потокобезопасно,
// но на большой нагрузке потоки будут ждать друг друга.
// Это базовая реализация, с ней потом сравним шардированную.
class GlobalMutexStorage final : public IStorage {
   public:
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
    mutable std::mutex m_;
    std::map<std::uint64_t, Item> items_;
    std::uint64_t next_id_ = 1;
};
