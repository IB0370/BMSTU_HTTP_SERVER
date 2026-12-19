#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "storage/global_mutex_storage.h"

TEST(Storage, CreateGivesGrowingId) {
    GlobalMutexStorage s;
    const Item a = s.create("one", 10);
    const Item b = s.create("two", 20);
    EXPECT_EQ(a.id, 1u);
    EXPECT_EQ(b.id, 2u);
    EXPECT_EQ(a.version, 1u);
    EXPECT_EQ(a.name, "one");
    EXPECT_EQ(a.value, 10);
}

TEST(Storage, GetExistingAndMissing) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 1);
    const auto got = s.get(a.id);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(got->name, "x");
    EXPECT_FALSE(s.get(999).has_value());
}

TEST(Storage, ReplaceIncrementsVersion) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 1);
    const Result r = s.replace(a.id, "y", 2, a.version);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.item.name, "y");
    EXPECT_EQ(r.item.value, 2);
    EXPECT_EQ(r.item.version, 2u);
}

TEST(Storage, ReplaceWithBadVersionConflicts) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 1);
    const Item b = s.replace(a.id, "y", 2, std::nullopt).item;
    const Result r = s.replace(a.id, "z", 3, a.version);
    EXPECT_EQ(r.status, Status::VersionConflict);
    const auto cur = s.get(a.id);
    ASSERT_TRUE(cur.has_value());
    EXPECT_EQ(cur->name, "y");
    EXPECT_EQ(cur->value, 2);
    EXPECT_EQ(cur->version, b.version);
}

TEST(Storage, PatchChangesOnlyGivenFields) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 1);
    const Result r = s.patch(a.id, std::nullopt, 5, a.version);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.item.name, "x");
    EXPECT_EQ(r.item.value, 5);
    EXPECT_EQ(r.item.version, 2u);
}

TEST(Storage, ListPagination) {
    GlobalMutexStorage s;
    for (int i = 0; i < 5; ++i) {
        s.create("n" + std::to_string(i), i);
    }
    const auto page = s.list(1, 2);
    ASSERT_EQ(page.size(), 2u);
    EXPECT_EQ(page[0].id, 2u);
    EXPECT_EQ(page[1].id, 3u);
    EXPECT_TRUE(s.list(10, 2).empty());
}

TEST(Storage, Remove) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 1);
    EXPECT_TRUE(s.remove(a.id));
    EXPECT_FALSE(s.remove(a.id));
    EXPECT_FALSE(s.get(a.id).has_value());
    const Item b = s.create("y", 2);
    EXPECT_EQ(b.id, 2u);  // id не переиспользуется
}

TEST(Storage, IncrementAndNotFound) {
    GlobalMutexStorage s;
    const Item a = s.create("x", 10);
    const Result r = s.increment(a.id, -3);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.item.value, 7);
    EXPECT_EQ(r.item.version, 2u);
    EXPECT_EQ(s.increment(12345, 1).status, Status::NotFound);
}

TEST(Storage, ConcurrentIncrement) {
    GlobalMutexStorage s;
    const Item a = s.create("counter", 0);
    const int threads = 8;
    const int per_thread = 10000;
    std::vector<std::thread> workers;
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&s, id = a.id, per_thread] {
            for (int i = 0; i < per_thread; ++i) {
                s.increment(id, 1);
            }
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    const auto cur = s.get(a.id);
    ASSERT_TRUE(cur.has_value());
    EXPECT_EQ(cur->value, 80000);
}
