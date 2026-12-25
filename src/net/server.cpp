
#include "server.h"

#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "http/http_parser.h"
#include "http/router.h"
#include "net/tcp_listener.h"

namespace net {
namespace {

constexpr int kMaxEvents = 64;
constexpr int kPollTimeoutMs = 100;

// Короткий ответ 400, когда запрос не удалось разобрать.
std::string bad_request() {
    const std::string body = "{\"error\":\"bad request\"}";
    return "HTTP/1.1 400 Bad Request\r\n"
           "Content-Type: application/json\r\n"
           "Content-Length: " +
           std::to_string(body.size()) +
           "\r\n"
           "Connection: close\r\n\r\n" +
           body;
}

}  // namespace

HttpServer::Connection::~Connection() {
    if (fd >= 0) {
        ::close(fd);
    }
}

HttpServer::HttpServer(std::uint16_t port, IStorage& storage, ThreadPool& pool)
    : port_(port), storage_(storage), pool_(pool) {}

void HttpServer::close_connection(const std::shared_ptr<Connection>& conn) {
    bool expected = false;
    if (conn->closed.compare_exchange_strong(expected, true) && epfd_ >= 0) {
        ::epoll_ctl(epfd_, EPOLL_CTL_DEL, conn->fd, nullptr);
    }
}

bool HttpServer::rearm(const std::shared_ptr<Connection>& conn, std::uint32_t events) {
    epoll_event ev{};
    ev.events = events;
    ev.data.fd = conn->fd;
    if (::epoll_ctl(epfd_, EPOLL_CTL_MOD, conn->fd, &ev) < 0) {
        close_connection(conn);
        return false;
    }
    return true;
}

void HttpServer::handle_connection(const std::shared_ptr<Connection>& conn) {
    std::lock_guard<std::mutex> lk(conn->m);
    char chunk[8192];
    bool peer_eof = false;
    bool io_error = false;

    // читаем всё, что уже пришло, пока не EAGAIN
    for (;;) {
        const ssize_t n = ::recv(conn->fd, chunk, sizeof(chunk), 0);
        if (n > 0) {
            conn->input.append(chunk, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            peer_eof = true;
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        }
        io_error = true;
        break;
    }

    if (io_error) {
        close_connection(conn);
        return;
    }

    // в буфере может лежать несколько запросов подряд (pipelining/keep-alive)
    http::HttpRequestParser parser;
    while (!conn->close_after_flush) {
        const http::ParseResult parsed = parser.parse(conn->input);
        if (parsed.status == http::ParseStatus::NeedMore) {
            break;
        }
        if (parsed.status == http::ParseStatus::Error) {
            conn->output += bad_request();
            conn->close_after_flush = true;
            break;
        }
        conn->output += http::handle_request(parsed.request, storage_);
        conn->input.erase(0, parsed.bytes_consumed);
        if (!parsed.request.keep_alive()) {
            conn->close_after_flush = true;
        }
    }

    if (peer_eof) {
        conn->close_after_flush = true;  // новых запросов уже не будет
    }

    while (!conn->output.empty()) {
        const ssize_t n = ::send(conn->fd, conn->output.data(), conn->output.size(), MSG_NOSIGNAL);
        if (n > 0) {
            conn->output.erase(0, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        close_connection(conn);
        return;
    }

    if (conn->output.empty()) {
        if (conn->close_after_flush) {
            close_connection(conn);
            return;
        }
        // ждём следующий запрос в этом же соединении
        rearm(conn, EPOLLIN | EPOLLONESHOT | EPOLLRDHUP);
        return;
    }

    // часть ответа ещё не ушла: попросим epoll разбудить, когда сокет станет writable
    const std::uint32_t out_events = EPOLLOUT | EPOLLONESHOT | (peer_eof ? 0u : EPOLLRDHUP);
    rearm(conn, out_events);
}

bool HttpServer::run(const std::atomic<bool>& stop) {
    TcpListener listener;
    if (!listener.listen_on(port_, 1024, true)) {
        return false;
    }

    epfd_ = ::epoll_create1(EPOLL_CLOEXEC);
    if (epfd_ < 0) {
        return false;
    }

    epoll_event listener_ev{};
    listener_ev.events = EPOLLIN;
    listener_ev.data.fd = listener.fd();
    if (::epoll_ctl(epfd_, EPOLL_CTL_ADD, listener.fd(), &listener_ev) < 0) {
        ::close(epfd_);
        epfd_ = -1;
        return false;
    }

    epoll_event events[kMaxEvents];

    while (!stop.load()) {
        const int n = ::epoll_wait(epfd_, events, kMaxEvents, kPollTimeoutMs);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (stop.load()) {
            break;
        }

        for (int i = 0; i < n; ++i) {
            const int fd = events[i].data.fd;
            if (fd == listener.fd()) {
                // слушающий сокет неблокирующий: принимаем всех, пока accept4 не скажет EAGAIN
                for (;;) {
                    const int client =
                        ::accept4(listener.fd(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (client < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        break;  // EAGAIN или ошибка
                    }
                    auto conn = std::make_shared<Connection>();
                    conn->fd = client;
                    epoll_event cev{};
                    cev.events = EPOLLIN | EPOLLONESHOT | EPOLLRDHUP;
                    cev.data.fd = client;
                    if (::epoll_ctl(epfd_, EPOLL_CTL_ADD, client, &cev) < 0) {
                        continue;  // conn выйдет из области видимости, деструктор закроет fd
                    }
                    connections_[client] = std::move(conn);
                }
                continue;
            }

            auto it = connections_.find(fd);
            if (it == connections_.end()) {
                continue;
            }
            auto conn = it->second;
            if (conn->closed.load()) {
                continue;
            }
            if (!pool_.submit([this, conn] { handle_connection(conn); })) {
                close_connection(conn);
            }
        }

        // убираем соединения, которые воркеры закрыли
        for (auto it = connections_.begin(); it != connections_.end();) {
            if (it->second->closed.load()) {
                ::epoll_ctl(epfd_, EPOLL_CTL_DEL, it->first, nullptr);
                it = connections_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // graceful shutdown: больше не принимаем, ждём задачи пула, закрываем соединения
    listener.close();
    pool_.shutdown();
    for (auto& kv : connections_) {
        if (kv.second->fd >= 0) {
            ::epoll_ctl(epfd_, EPOLL_CTL_DEL, kv.first, nullptr);
        }
    }
    connections_.clear();

    if (epfd_ >= 0) {
        ::close(epfd_);
        epfd_ = -1;
    }
    return true;
}

}  // namespace net

}

}  // namespace net
