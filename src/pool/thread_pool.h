#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

class ThreadPool {
   public:
    using Task = std::function<void()>;

    explicit ThreadPool(std::size_t threads) {
        if (threads == 0) {
            threads = 1;
        }
        for (std::size_t i = 0; i < threads; ++i) {
            workers_.push_back(std::make_unique<Worker>());
        }
        for (std::size_t i = 0; i < threads; ++i) {
            threads_.emplace_back([this, i] { run(i); });
        }
    }

    ~ThreadPool() { shutdown(); }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    bool submit(Task task) {
        if (stop_.load()) {
            return false;
        }
        const std::size_t i = next_.fetch_add(1) % workers_.size();
        {
            std::lock_guard<std::mutex> lk(workers_[i]->m);
            workers_[i]->q.push_back(std::move(task));
        }
        pending_.fetch_add(1);
        // короткий захват: защита от потерянного пробуждения
        { std::lock_guard<std::mutex> lk(sleep_m_); }
        sleep_cv_.notify_one();
        return true;
    }

    void shutdown() {
        if (stop_.exchange(true)) {
            return;
        }
        { std::lock_guard<std::mutex> lk(sleep_m_); }
        sleep_cv_.notify_all();
        for (auto& t : threads_) {
            if (t.joinable()) {
                t.join();
            }
        }
    }

   private:
    struct alignas(64) Worker {
        std::mutex m;
        std::deque<Task> q;
    };

    bool pop_own(std::size_t id, Task& out) {
        std::lock_guard<std::mutex> lk(workers_[id]->m);
        auto& q = workers_[id]->q;
        if (q.empty()) {
            return false;
        }
        out = std::move(q.back());  // свои задачи — с конца
        q.pop_back();
        return true;
    }

    bool steal(std::size_t id, Task& out) {
        const std::size_t n = workers_.size();
        for (std::size_t k = 1; k < n; ++k) {
            Worker& victim = *workers_[(id + k) % n];
            std::unique_lock<std::mutex> lk(victim.m, std::try_to_lock);
            if (!lk.owns_lock() || victim.q.empty()) {
                continue;
            }
            out = std::move(victim.q.front());  // чужие — с начала
            victim.q.pop_front();
            return true;
        }
        return false;
    }

    void run(std::size_t id) {
        for (;;) {
            Task task;
            if (pop_own(id, task) || steal(id, task)) {
                pending_.fetch_sub(1);
                try {
                    task();
                } catch (...) {
                    // задача не должна ронять поток
                }
                continue;
            }
            std::unique_lock<std::mutex> lk(sleep_m_);
            sleep_cv_.wait(lk, [this] { return stop_.load() || pending_.load() > 0; });
            if (stop_.load() && pending_.load() == 0) {
                return;
            }
        }
    }

    std::vector<std::unique_ptr<Worker>> workers_;
    std::vector<std::thread> threads_;
    std::atomic<std::size_t> next_{0};
    std::atomic<std::size_t> pending_{0};
    std::atomic<bool> stop_{false};
    std::mutex sleep_m_;
    std::condition_variable sleep_cv_;
};
