
#include "router.h"

#include <cctype>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace http {

namespace {

using json = nlohmann::json;

// собирает http ответ с нужным статусом и заголовками
std::string build_response(int status_code, std::string_view status_text, std::string_view body,
                           bool keep_alive) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << status_code << ' ' << status_text << "\r\n";
    if (!body.empty()) {
        oss << "Content-Type: application/json\r\n";
    }
    oss << "Content-Length: " << body.size() << "\r\n"
        << "Connection: " << (keep_alive ? "keep-alive" : "close") << "\r\n"
        << "\r\n"
        << body;
    return oss.str();
}

// быстрый хелпер для json ответов
std::string json_response(int status_code, std::string_view status_text, std::string_view json_body,
                          bool keep_alive) {
    return build_response(status_code, status_text, json_body, keep_alive);
}

// переводит item в json
json item_to_json(const Item& item) {
    return json{
        {"id", item.id}, {"name", item.name}, {"value", item.value}, {"version", item.version}};
}

// переводит список item в json массив
std::string items_to_json_array(const std::vector<Item>& items) {
    json arr = json::array();
    for (const auto& item : items) {
        arr.push_back(item_to_json(item));
    }
    return arr.dump();
}

// парсит положительное или нулевое целое число без исключений
bool parse_u64(std::string_view sv, std::uint64_t& out) {
    if (sv.empty()) {
        return false;
    }
    std::uint64_t val = 0;
    for (unsigned char ch : sv) {
        if (!std::isdigit(ch)) {
            return false;
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(ch - '0');
        if (val > (UINT64_MAX - digit) / 10) {
            return false;
        }
        val = val * 10 + digit;
    }
    out = val;
    return true;
}

// достает offset и limit из query_params
bool parse_pagination(const std::unordered_map<std::string, std::string>& query_params,
                      std::size_t& offset, std::size_t& limit) {
    offset = 0;
    limit = 100;
    constexpr std::size_t kMaxLimit = 1000;

    if (const auto it = query_params.find("offset"); it != query_params.end()) {
        std::uint64_t num = 0;
        if (!parse_u64(it->second, num)) {
            return false;
        }
        offset = static_cast<std::size_t>(num);
    }

    if (const auto it = query_params.find("limit"); it != query_params.end()) {
        std::uint64_t num = 0;
        if (!parse_u64(it->second, num)) {
            return false;
        }
        limit = static_cast<std::size_t>(num);
        if (limit > kMaxLimit) {
            limit = kMaxLimit;
        }
    }

    return true;
}

// проверяет пути вида /items/{id} или /items/{id}/increment
bool match_item_path(std::string_view path, bool need_increment, std::uint64_t& id,
                     bool& invalid_id) {
    invalid_id = false;
    constexpr std::string_view prefix = "/items/";
    if (path.substr(0, prefix.size()) != prefix) {
        return false;
    }

    const std::string_view rest = path.substr(prefix.size());
    if (rest.empty()) {
        return false;
    }

    if (!need_increment) {
        if (rest.find('/') != std::string_view::npos) {
            return false;
        }
        if (!parse_u64(rest, id)) {
            invalid_id = true;
        }
        return true;
    }

    constexpr std::string_view suffix = "/increment";
    if (rest.size() <= suffix.size() || rest.substr(rest.size() - suffix.size()) != suffix) {
        return false;
    }

    const std::string_view id_part = rest.substr(0, rest.size() - suffix.size());
    if (id_part.empty() || id_part.find('/') != std::string_view::npos) {
        return false;
    }
    if (!parse_u64(id_part, id)) {
        invalid_id = true;
    }
    return true;
}

// переводит статус хранилища в http ответ
std::string result_to_response(const Result& res, int ok_code, std::string_view ok_text,
                               bool keep) {
    switch (res.status) {
        case Status::Ok:
            return json_response(ok_code, ok_text, item_to_json(res.item).dump(), keep);
        case Status::NotFound:
            return json_response(404, "Not Found", R"({"error":"not found"})", keep);
        case Status::VersionConflict:
            return json_response(409, "Conflict", R"({"error":"version conflict"})", keep);
    }
    return json_response(500, "Internal Server Error", R"({"error":"internal error"})", keep);
}

// парсит тело как json объект без исключений
std::optional<json> parse_json_body(const std::string& body) {
    if (body.empty()) {
        return std::nullopt;
    }
    json parsed = json::parse(body, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return std::nullopt;
    }
    return parsed;
}

}  // namespace

std::string handle_request(const HttpRequest& req, IStorage& storage) {
    const bool keep = req.keep_alive();

    try {
        const std::string_view path = req.path;

        // проверка состояния сервера
        if (path == "/health") {
            if (req.method == "GET") {
                return json_response(200, "OK", R"({"status":"ok"})", keep);
            }
            return json_response(405, "Method Not Allowed", R"({"error":"method not allowed"})",
                                 keep);
        }

        // список и создание элемента
        if (path == "/items") {
            if (req.method == "GET") {
                std::size_t offset = 0;
                std::size_t limit = 100;
                if (!parse_pagination(req.query_params, offset, limit)) {
                    return json_response(400, "Bad Request", R"({"error":"invalid query"})", keep);
                }
                return json_response(200, "OK", items_to_json_array(storage.list(offset, limit)),
                                     keep);
            }

            if (req.method == "POST") {
                const auto body = parse_json_body(req.body);
                if (!body || !body->contains("name") || !body->contains("value") ||
                    !(*body)["name"].is_string() || !(*body)["value"].is_number_integer()) {
                    return json_response(400, "Bad Request", R"({"error":"invalid body"})", keep);
                }
                const Item created = storage.create((*body)["name"].get<std::string>(),
                                                    (*body)["value"].get<std::int64_t>());
                return json_response(201, "Created", item_to_json(created).dump(), keep);
            }

            return json_response(405, "Method Not Allowed", R"({"error":"method not allowed"})",
                                 keep);
        }

        std::uint64_t id = 0;
        bool invalid_id = false;

        // инкремент по id
        if (match_item_path(path, true, id, invalid_id)) {
            if (req.method != "POST") {
                return json_response(405, "Method Not Allowed", R"({"error":"method not allowed"})",
                                     keep);
            }
            if (invalid_id) {
                return json_response(400, "Bad Request", R"({"error":"invalid id"})", keep);
            }
            const auto body = parse_json_body(req.body);
            if (!body || !body->contains("delta") || !(*body)["delta"].is_number_integer()) {
                return json_response(400, "Bad Request", R"({"error":"invalid body"})", keep);
            }
            return result_to_response(storage.increment(id, (*body)["delta"].get<std::int64_t>()),
                                      200, "OK", keep);
        }

        // операции с конкретным элементом по id
        if (match_item_path(path, false, id, invalid_id)) {
            if (invalid_id && (req.method == "GET" || req.method == "PUT" ||
                               req.method == "PATCH" || req.method == "DELETE")) {
                return json_response(400, "Bad Request", R"({"error":"invalid id"})", keep);
            }

            if (req.method == "GET") {
                const auto item = storage.get(id);
                if (!item) {
                    return json_response(404, "Not Found", R"({"error":"not found"})", keep);
                }
                return json_response(200, "OK", item_to_json(*item).dump(), keep);
            }

            if (req.method == "PUT") {
                const auto body = parse_json_body(req.body);
                if (!body || !body->contains("name") || !body->contains("value") ||
                    !(*body)["name"].is_string() || !(*body)["value"].is_number_integer()) {
                    return json_response(400, "Bad Request", R"({"error":"invalid body"})", keep);
                }
                std::optional<std::uint64_t> expected_version;
                if (body->contains("version") && !(*body)["version"].is_null()) {
                    if (!(*body)["version"].is_number_unsigned()) {
                        return json_response(400, "Bad Request", R"({"error":"invalid version"})",
                                             keep);
                    }
                    expected_version = (*body)["version"].get<std::uint64_t>();
                }
                return result_to_response(
                    storage.replace(id, (*body)["name"].get<std::string>(),
                                    (*body)["value"].get<std::int64_t>(), expected_version),
                    200, "OK", keep);
            }

            if (req.method == "PATCH") {
                const auto body = parse_json_body(req.body);
                if (!body) {
                    return json_response(400, "Bad Request", R"({"error":"invalid body"})", keep);
                }
                std::optional<std::string> name;
                std::optional<std::int64_t> value;
                std::optional<std::uint64_t> expected_version;

                if (body->contains("name") && !(*body)["name"].is_null()) {
                    if (!(*body)["name"].is_string()) {
                        return json_response(400, "Bad Request", R"({"error":"invalid name"})",
                                             keep);
                    }
                    name = (*body)["name"].get<std::string>();
                }
                if (body->contains("value") && !(*body)["value"].is_null()) {
                    if (!(*body)["value"].is_number_integer()) {
                        return json_response(400, "Bad Request", R"({"error":"invalid value"})",
                                             keep);
                    }
                    value = (*body)["value"].get<std::int64_t>();
                }
                if (body->contains("version") && !(*body)["version"].is_null()) {
                    if (!(*body)["version"].is_number_unsigned()) {
                        return json_response(400, "Bad Request", R"({"error":"invalid version"})",
                                             keep);
                    }
                    expected_version = (*body)["version"].get<std::uint64_t>();
                }

                return result_to_response(storage.patch(id, name, value, expected_version), 200,
                                          "OK", keep);
            }

            if (req.method == "DELETE") {
                if (!storage.remove(id)) {
                    return json_response(404, "Not Found", R"({"error":"not found"})", keep);
                }
                return build_response(204, "No Content", "", keep);
            }

            return json_response(405, "Method Not Allowed", R"({"error":"method not allowed"})",
                                 keep);
        }

        // неизвестный маршрут
        return json_response(404, "Not Found", R"({"error":"not found"})", keep);
    } catch (...) {
        // страховка от падения сервера при неожиданном исключении
        return json_response(500, "Internal Server Error", R"({"error":"internal error"})", keep);
    }
}

}  // namespace http
