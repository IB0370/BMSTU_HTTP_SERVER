#include "global_mutex_storage.h"

#include <utility>

Item GlobalMutexStorage::create(std::string name, std::int64_t value) {
    std::lock_guard<std::mutex> lock(m_);
    Item item;
    item.id = next_id_++;
    item.name = std::move(name);
    item.value = value;
    item.version = 1;
    items_[item.id] = item;
    return item;
}

std::optional<Item> GlobalMutexStorage::get(std::uint64_t id) const {
    std::lock_guard<std::mutex> lock(m_);
    auto it = items_.find(id);
    if (it == items_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<Item> GlobalMutexStorage::list(std::size_t offset, std::size_t limit) const {
    std::lock_guard<std::mutex> lock(m_);
    std::vector<Item> result;
    std::size_t skipped = 0;
    for (const auto& entry : items_) {
        if (skipped < offset) {
            ++skipped;
            continue;
        }
        if (result.size() == limit) {
            break;
        }
        result.push_back(entry.second);
    }
    return result;
}

Result GlobalMutexStorage::replace(std::uint64_t id, std::string name, std::int64_t value,
                                   std::optional<std::uint64_t> expected_version) {
    std::lock_guard<std::mutex> lock(m_);
    auto it = items_.find(id);
    if (it == items_.end()) {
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

Result GlobalMutexStorage::patch(std::uint64_t id, std::optional<std::string> name,
                                 std::optional<std::int64_t> value,
                                 std::optional<std::uint64_t> expected_version) {
    std::lock_guard<std::mutex> lock(m_);
    auto it = items_.find(id);
    if (it == items_.end()) {
        return {Status::NotFound, {}};
    }
    if (expected_version && *expected_version != it->second.version) {
        return {Status::VersionConflict, {}};
    }
    // если ни одного поля не передали, объект не менялся и версию не трогаем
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

bool GlobalMutexStorage::remove(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(m_);
    return items_.erase(id) > 0;
}

Result GlobalMutexStorage::increment(std::uint64_t id, std::int64_t delta) {
    std::lock_guard<std::mutex> lock(m_);
    auto it = items_.find(id);
    if (it == items_.end()) {
        return {Status::NotFound, {}};
    }
    it->second.value += delta;
    ++it->second.version;
    return {Status::Ok, it->second};
}
