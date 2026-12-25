// race_test — интеграционный тест на гонку.
// Создаёт объект, затем CLIENTS потоков по INCREMENTS раз делают
// POST /items/{id}/increment {"delta":1} и проверяют, что value == CLIENTS * INCREMENTS.
//
// Запуск: ./build/race_test [port] [clients] [increments]
// По умолчанию: порт 8080, 1000 клиентов, 100 инкрементов (сценарий из задания).

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Response {
    int status = 0;
    std::string body;
};

int connect_to(int port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<std::uint16_t>(port));
    if (::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
        ::close(fd);
        return -1;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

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
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

std::string make_request(const std::string& method, const std::string& path,
                         const std::string& body, const std::string& connection) {
    std::string req = method + " " + path + " HTTP/1.1\r\n";
    req += "Host: localhost\r\n";
    if (!body.empty()) {
        req += "Content-Type: application/json\r\n";
    }
    req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    req += "Connection: " + connection + "\r\n\r\n";
    req += body;
    return req;
}

// Читает из сокета один HTTP-ответ (заголовки + Content-Length байт тела).
bool read_response(int fd, Response& out) {
    std::string buf;
    char tmp[4096];
    std::size_t header_end = std::string::npos;

    while ((header_end = buf.find("\r\n\r\n")) == std::string::npos) {
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        buf.append(tmp, static_cast<std::size_t>(n));
    }

    // первая строка: "HTTP/1.1 200 OK"
    const std::size_t line_end = buf.find("\r\n");
    const std::size_t sp = buf.find(' ');
    if (line_end == std::string::npos || sp == std::string::npos) {
        return false;
    }
    try {
        out.status = std::stoi(buf.substr(sp + 1, 3));
    } catch (...) {
        return false;
    }

    // ищем Content-Length среди заголовков (имя без учёта регистра)
    std::size_t content_length = 0;
    std::size_t pos = line_end + 2;
    while (pos < header_end) {
        const std::size_t eol = buf.find("\r\n", pos);
        if (eol == std::string::npos || eol > header_end) {
            break;
        }
        const std::string line = buf.substr(pos, eol - pos);
        const std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = line.substr(0, colon);
            for (char& c : name) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (name == "content-length") {
                try {
                    content_length = static_cast<std::size_t>(std::stoul(line.substr(colon + 1)));
                } catch (...) {
                    return false;
                }
            }
        }
        pos = eol + 2;
    }

    const std::size_t body_start = header_end + 4;
    while (buf.size() < body_start + content_length) {
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        buf.append(tmp, static_cast<std::size_t>(n));
    }

    out.body = buf.substr(body_start, content_length);
    return true;
}

bool request_once(int fd, const std::string& request, Response& out) {
    return send_all(fd, request) && read_response(fd, out);
}

}  // namespace

int main(int argc, char** argv) {
    int port = 8080;
    int clients = 1000;
    int increments = 100;
    if (argc > 1) port = std::atoi(argv[1]);
    if (argc > 2) clients = std::atoi(argv[2]);
    if (argc > 3) increments = std::atoi(argv[3]);
    if (port <= 0 || port > 65535 || clients <= 0 || increments <= 0) {
        std::cerr << "usage: race_test [port] [clients] [increments]\n";
        return 2;
    }

    // 1. создаём объект
    int fd = connect_to(port);
    if (fd < 0) {
        std::perror("connect");
        return 1;
    }
    Response resp;
    if (!request_once(
            fd, make_request("POST", "/items", "{\"name\":\"race\",\"value\":0}", "close"), resp) ||
        resp.status != 201) {
        std::cerr << "POST /items failed: status " << resp.status << "\n";
        ::close(fd);
        return 1;
    }
    ::close(fd);

    long long id = 0;
    try {
        id = nlohmann::json::parse(resp.body).at("id").get<long long>();
    } catch (...) {
        std::cerr << "cannot parse POST /items response: " << resp.body << "\n";
        return 1;
    }

    // 2. клиенты параллельно бьют в increment
    std::atomic<long long> ok{0};
    std::atomic<long long> errors{0};
    const std::string req_body = "{\"delta\":1}";
    const std::string request =
        make_request("POST", "/items/" + std::to_string(id) + "/increment", req_body, "keep-alive");

    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(clients));
    for (int t = 0; t < clients; ++t) {
        threads.emplace_back([&] {
            const int cfd = connect_to(port);
            if (cfd < 0) {
                errors.fetch_add(increments);
                return;
            }
            for (int i = 0; i < increments; ++i) {
                Response r;
                if (!request_once(cfd, request, r) || r.status != 200) {
                    errors.fetch_add(1);
                    break;
                }
                ok.fetch_add(1);
            }
            ::close(cfd);
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    // 3. проверяем итог
    fd = connect_to(port);
    if (fd < 0) {
        std::perror("connect");
        return 1;
    }
    if (!request_once(fd, make_request("GET", "/items/" + std::to_string(id), "", "close"), resp) ||
        resp.status != 200) {
        std::cerr << "GET /items/" << id << " failed: status " << resp.status << "\n";
        ::close(fd);
        return 1;
    }
    ::close(fd);

    long long value = -1;
    try {
        value = nlohmann::json::parse(resp.body).at("value").get<long long>();
    } catch (...) {
        std::cerr << "cannot parse GET response: " << resp.body << "\n";
        return 1;
    }

    const long long expected = static_cast<long long>(clients) * increments;
    std::cout << "clients=" << clients << " increments=" << increments << " ok=" << ok.load()
              << " errors=" << errors.load() << " value=" << value << " expected=" << expected
              << "\n";
    if (errors.load() != 0 || value != expected) {
        std::cout << "FAIL\n";
        return 1;
    }
    std::cout << "OK\n";
    return 0;
}
