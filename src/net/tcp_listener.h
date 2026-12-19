#pragma once

#include <atomic>
#include <cstdint>

namespace net {

// обертка над слушающим tcp сокетом чтобы не таскать сырые дескрипторы руками
class TcpListener {
   public:
    TcpListener() = default;
    ~TcpListener();

    // запрещаем копирование чтобы два объекта не закрыли один и тот же сокет
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    // разрешаем перемещение и забираем владение дескриптором у другого объекта
    TcpListener(TcpListener&& other) noexcept;
    TcpListener& operator=(TcpListener&& other) noexcept;

    // создает сокет ставит reuseaddr делает bind и listen по умолчанию backlog 1024 под нагрузку
    // nonblocking пригодится когда перейдем на epoll реактор без зависаний
    bool listen_on(uint16_t port, int backlog = 1024, bool nonblocking = false);

    // принимает одно входящее соединение и возвращает его fd или -1 при ошибке или остановке
    // stop позволяет аккуратно выйти из цикла по сигналу остановки
    int accept_client(const std::atomic<bool>& stop) const;

    // закрывает слушающий сокет если он еще открыт
    void close();

    // проверяет жив ли еще дескриптор
    bool is_open() const noexcept { return fd_ >= 0; }

    // отдает сырой fd например для регистрации в epoll
    int fd() const noexcept { return fd_; }

   private:
    int fd_ = -1;
};

}  // namespace net
