#include "tcp_listener.h"

#include <arpa/inet.h>  // для перевода порта и адреса в сетевой порядок байт htonl и htons
#include <fcntl.h>  // для fcntl и флага o_nonblock чтобы делать сокет неблокирующим
#include <netinet/in.h>  // для структуры адреса sockaddr_in и константы inaddr_any
#include <sys/socket.h>  // для создания и настройки сокета socket setsockopt bind listen accept
#include <unistd.h>  // для закрытия дескриптора через close

#include <cerrno>

namespace net {

namespace {

// переводит дескриптор в неблокирующий режим если это нужно для реактора
bool set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) >= 0;
}

}  // namespace

TcpListener::~TcpListener() {
    // при выходе из области видимости сами чистим сокет если забыли закрыть явно
    close();
}

TcpListener::TcpListener(TcpListener&& other) noexcept : fd_(other.fd_) {
    // обнуляем старый fd чтобы деструктор other не закрыл наш сокет
    other.fd_ = -1;
}

TcpListener& TcpListener::operator=(TcpListener&& other) noexcept {
    if (this != &other) {
        // сначала закрываем свой текущий сокет если он был открыт
        close();
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

bool TcpListener::listen_on(uint16_t port, int backlog, bool nonblocking) {
    // если до этого уже слушали другой порт аккуратно закрываем старый сокет
    close();

    // создаем обычный потоковый tcp сокет поверх ipv4
    int sock_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd < 0) {
        return false;
    }

    // включаем reuseaddr чтобы после перезапуска сервера не упереться в time_wait
    int opt = 1;
    if (::setsockopt(sock_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        ::close(sock_fd);
        return false;
    }

    // при необходимости сразу переводим слушающий сокет в неблокирующий режим
    if (nonblocking && !set_nonblocking(sock_fd)) {
        ::close(sock_fd);
        return false;
    }

    // биндимся(привязка созданного сокета к конкретному IP-адресу и номеру порта на компьютере) на
    // все интерфейсы по переданному порту
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (::bind(sock_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(sock_fd);
        return false;
    }

    // запускаем очередь входящих подключений
    if (::listen(sock_fd, backlog) < 0) {
        ::close(sock_fd);
        return false;
    }

    fd_ = sock_fd;
    return true;
}

int TcpListener::accept_client(const std::atomic<bool>& stop) const {
    if (fd_ < 0) {
        return -1;
    }

    while (true) {
        // если пришел сигнал остановки не лезем в новый accept
        if (stop.load()) {
            return -1;
        }

        int client_fd = ::accept(fd_, nullptr, nullptr);
        if (client_fd < 0) {
            if (errno == EINTR) {
                // прервали сигналом но если пора сворачиваться выходим из цикла
                if (stop.load()) {
                    return -1;
                }
                continue;
            }
            return -1;
        }
        return client_fd;
    }
}

void TcpListener::close() {
    // закрываем только валидный дескриптор и сбрасываем в -1 от двойного закрытия
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

}  // namespace net
