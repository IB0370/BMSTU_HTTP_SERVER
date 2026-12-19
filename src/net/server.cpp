#include "server.h"

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <string>

#include "http/http_parser.h"
#include "http/router.h"
#include "net/tcp_listener.h"

namespace net {
namespace {

// Отправить все байты: write может записать меньше, чем просили.
bool send_all(int fd, const std::string& data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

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

HttpServer::HttpServer(std::uint16_t port, IStorage& storage) : port_(port), storage_(storage) {}

bool HttpServer::run(const std::atomic<bool>& stop) {
    TcpListener listener;
    if (!listener.listen_on(port_)) {
        return false;
    }

    http::HttpRequestParser parser;

    while (!stop.load()) {
        const int client = listener.accept_client(stop);
        if (client < 0) {
            if (stop.load()) {
                break;
            }
            continue;
        }

        std::string buffer;
        char chunk[4096];
        bool keep_alive = true;

        // Пока клиент не попросит close, читаем из того же соединения новые запросы.
        while (keep_alive && !stop.load()) {
            const ssize_t n = ::recv(client, chunk, sizeof(chunk), 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (n == 0) {
                break;  // клиент закрыл соединение
            }
            buffer.append(chunk, static_cast<std::size_t>(n));

            // в буфере может лежать сразу несколько запросов подряд
            while (keep_alive) {
                const http::ParseResult parsed = parser.parse(buffer);
                if (parsed.status == http::ParseStatus::NeedMore) {
                    break;
                }
                if (parsed.status == http::ParseStatus::Error) {
                    send_all(client, bad_request());
                    keep_alive = false;
                    break;
                }
                const std::string response = http::handle_request(parsed.request, storage_);
                if (!send_all(client, response)) {
                    keep_alive = false;
                    break;
                }
                buffer.erase(0, parsed.bytes_consumed);
                keep_alive = parsed.request.keep_alive();
            }
        }
        ::close(client);
    }
    return true;
}

}  // namespace net
