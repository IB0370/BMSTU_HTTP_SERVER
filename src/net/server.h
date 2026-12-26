#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "pool/thread_pool.h"
#include "storage/storage.h"

namespace net {

// HTTP-сервер v0.3: epoll-реактор принимает соединения и отдаёт готовые
// события в work-stealing пул потоков.
class HttpServer {
   public:
    HttpServer(std::uint16_t port, IStorage& storage, ThreadPool& pool);

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    // Блокирующий цикл. Возвращает true, если остановились по флагу stop.
    bool run(const std::atomic<bool>& stop);

   private:
    struct Connection {
        int fd = -1;
        std::string input;  // прочитанные байты, ещё не разобранные
        std::string output;  // ответ, который ещё не дописан клиенту
        bool close_after_flush = false;
        std::atomic<bool> closed{false};
        std::mutex m;  // сериализует обработку одного соединения

        ~Connection();
    };

    void handle_connection(const std::shared_ptr<Connection>& conn);
    void close_connection(const std::shared_ptr<Connection>& conn);
    bool rearm(const std::shared_ptr<Connection>& conn, std::uint32_t events);

    std::uint16_t port_;
    IStorage& storage_;
    ThreadPool& pool_;
    int epfd_ = -1;
    std::unordered_map<int, std::shared_ptr<Connection>> connections_;
};

}  // namespace net
