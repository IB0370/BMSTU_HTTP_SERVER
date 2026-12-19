#pragma once

#include <atomic>
#include <cstdint>

#include "storage/storage.h"

namespace net {

// Простейший HTTP-сервер для v0.1.
// Слушает порт и обрабатывает соединения по одному: приняли, читаем запросы,
// отвечаем, пока клиент не закроет соединение или не попросит Connection: close.
// epoll и пул потоков появятся позже, в v0.3.
class HttpServer {
   public:
    HttpServer(std::uint16_t port, IStorage& storage);

    // Блокирующий цикл. Возвращает true, если остановились по флагу stop.
    bool run(const std::atomic<bool>& stop);

   private:
    std::uint16_t port_;
    IStorage& storage_;
};

}  // namespace net
