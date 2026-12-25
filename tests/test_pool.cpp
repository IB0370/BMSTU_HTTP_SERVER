#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "pool/thread_pool.h"

TEST(ThreadPool, SumOf100000Tasks) {
    ThreadPool pool(4);
    std::atomic<long long> sum{0};
    for (int i = 1; i <= 100000; ++i) {
        pool.submit([&sum, i] { sum.fetch_add(i); });
    }
    pool.shutdown();
    EXPECT_EQ(sum.load(), 100000LL * 100001 / 2);
}

TEST(ThreadPool, SubmitAfterShutdownReturnsFalse) {
    ThreadPool pool(2);
    pool.shutdown();
    EXPECT_FALSE(pool.submit([] {}));
}

TEST(ThreadPool, ZeroThreadsStillRuns) {
    ThreadPool pool(0);
    std::atomic<int> x{0};
    pool.submit([&x] { x = 42; });
    pool.shutdown();
    EXPECT_EQ(x.load(), 42);
}

TEST(ThreadPool, DestructorWaitsForTasks) {
    std::atomic<int> x{0};
    {
        ThreadPool pool(2);
        pool.submit([&x] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            x = 1;
        });
    }
    EXPECT_EQ(x.load(), 1);
}
