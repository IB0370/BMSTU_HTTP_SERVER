#include "http_parser.h"

#include <cctype>
#include <charconv>
#include <string_view>

namespace http {

namespace {

// переводим строку в нижний регистр по ascii без сюрпризов на отрицательных char
std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// срезаем пробелы и табы по краям значения
std::string_view trim_ows(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }
    return sv;
}

// переводим один hex символ в число от 0 до 15 или возвращаем -1
int hex_val(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

// декодируем + и %xx в query чтобы параметры типа %20 не ломали значения
std::string url_decode_query(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());

    for (std::size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '+') {
            out.push_back(' ');
        } else if (sv[i] == '%' && i + 2 < sv.size()) {
            const int hi = hex_val(sv[i + 1]);
            const int lo = hex_val(sv[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(sv[i]);
        } else {
            out.push_back(sv[i]);
        }
    }
    return out;
}

// режем строку вида a=1&b=2 на пары ключ значение
void parse_query_string(std::string_view query,
                        std::unordered_map<std::string, std::string>& out) {
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view pair =
            (amp == std::string_view::npos) ? query : query.substr(0, amp);

        if (!pair.empty()) {
            const std::size_t eq = pair.find('=');
            if (eq == std::string_view::npos) {
                out[url_decode_query(pair)] = "";
            } else {
                out[url_decode_query(pair.substr(0, eq))] =
                    url_decode_query(pair.substr(eq + 1));
            }
        }

        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1);
    }
}

// проверяем есть ли в списке через запятую нужный токен вроде close или keep-alive
bool has_connection_token(std::string_view header_val, std::string_view token) {
    while (!header_val.empty()) {
        const std::size_t comma = header_val.find(',');
        const std::string_view part =
            (comma == std::string_view::npos) ? header_val : header_val.substr(0, comma);
        const std::string tok = to_lower_ascii(trim_ows(part));
        if (tok == token) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        header_val.remove_prefix(comma + 1);
    }
    return false;
}

} // namespace

std::optional<std::string> HttpRequest::get_header(std::string_view name) const {
    // ключи в headers уже приведены к нижнему регистру при разборе
    const auto it = headers.find(to_lower_ascii(name));
    if (it == headers.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool HttpRequest::keep_alive() const {
    const auto conn = get_header("Connection");
    if (conn.has_value()) {
        if (has_connection_token(*conn, "close")) {
            return false;
        }
        if (has_connection_token(*conn, "keep-alive")) {
            return true;
        }
    }
    // в http 1.1 соединение живёт по умолчанию если явно не просили close
    return version == "HTTP/1.1";
}

HttpRequestParser::HttpRequestParser(ParserLimits limits) : limits_(limits) {}

ParseResult HttpRequestParser::parse(std::string_view buffer) const {
    ParseResult result;

    // ищем конец блока заголовков пустую строку \r\n\r\n
    const std::size_t header_end = buffer.find("\r\n\r\n");
    if (header_end == std::string_view::npos) {
        if (buffer.size() > limits_.max_header_bytes) {
            result.status = ParseStatus::Error;
            result.error_message = "Headers exceed max_header_bytes";
            return result;
        }
        // заголовки ещё не доехали полностью ждём следующие байты из сокета
        result.status = ParseStatus::NeedMore;
        return result;
    }

    const std::size_t headers_total_size = header_end + 4;
    if (headers_total_size > limits_.max_header_bytes) {
        result.status = ParseStatus::Error;
        result.error_message = "Headers exceed max_header_bytes";
        return result;
    }

    const std::string_view head_block = buffer.substr(0, header_end);
    const std::size_t first_crlf = head_block.find("\r\n");
    if (first_crlf == std::string_view::npos) {
        result.status = ParseStatus::Error;
        result.error_message = "Malformed request line";
        return result;
    }

    const std::string_view request_line = head_block.substr(0, first_crlf);

    // стартовая строка должна быть вида METHOD SP RAW_TARGET SP VERSION
    const std::size_t sp1 = request_line.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) {
        result.status = ParseStatus::Error;
        result.error_message = "Invalid request line: missing method";
        return result;
    }

    const std::size_t sp2 = request_line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos || sp2 == sp1 + 1 || sp2 + 1 >= request_line.size()) {
        result.status = ParseStatus::Error;
        result.error_message = "Invalid request line: missing target or version";
        return result;
    }

    // лишних пробелов после версии быть не должно
    if (request_line.find(' ', sp2 + 1) != std::string_view::npos) {
        result.status = ParseStatus::Error;
        result.error_message = "Invalid request line: extra spaces";
        return result;
    }

    HttpRequest req;
    req.method = std::string(request_line.substr(0, sp1));
    req.raw_target = std::string(request_line.substr(sp1 + 1, sp2 - (sp1 + 1)));
    req.version = std::string(request_line.substr(sp2 + 1));

    if (req.raw_target.empty()) {
        result.status = ParseStatus::Error;
        result.error_message = "Empty request target";
        return result;
    }

    if (req.version != "HTTP/1.1" && req.version != "HTTP/1.0") {
        result.status = ParseStatus::Error;
        result.error_message = "Unsupported HTTP version";
        return result;
    }

    // отделяем путь от query строки если есть знак вопроса
    const std::size_t qmark = req.raw_target.find('?');
    if (qmark == std::string::npos) {
        req.path = req.raw_target;
    } else {
        req.path = req.raw_target.substr(0, qmark);
        parse_query_string(std::string_view(req.raw_target).substr(qmark + 1), req.query_params);
    }

    if (req.path.empty()) {
        result.status = ParseStatus::Error;
        result.error_message = "Empty request path";
        return result;
    }

    // читаем заголовки построчно до конца head_block
    std::size_t pos = first_crlf + 2;
    while (pos < head_block.size()) {
        const std::size_t line_end = head_block.find("\r\n", pos);
        const std::string_view line = (line_end == std::string_view::npos)
                                          ? head_block.substr(pos)
                                          : head_block.substr(pos, line_end - pos);

        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) {
            result.status = ParseStatus::Error;
            result.error_message = "Malformed header line";
            return result;
        }

        const std::string_view name_sv = line.substr(0, colon);
        // пробел или таб перед двоеточием по rfc запрещён
        if (!name_sv.empty() && (name_sv.back() == ' ' || name_sv.back() == '\t')) {
            result.status = ParseStatus::Error;
            result.error_message = "Whitespace before colon in header";
            return result;
        }

        const std::string_view val_sv = trim_ows(line.substr(colon + 1));
        req.headers[to_lower_ascii(name_sv)] = std::string(val_sv);

        if (line_end == std::string_view::npos) {
            break;
        }
        pos = line_end + 2;
    }

    // в http 1.1 заголовок Host обязателен
    if (req.version == "HTTP/1.1" && !req.get_header("Host").has_value()) {
        result.status = ParseStatus::Error;
        result.error_message = "Missing Host header in HTTP/1.1";
        return result;
    }

    // достаём длину тела из Content-Length если он передан
    std::size_t content_length = 0;
    if (const auto cl = req.get_header("Content-Length"); cl.has_value()) {
        const std::string_view cl_sv = trim_ows(*cl);
        if (cl_sv.empty()) {
            result.status = ParseStatus::Error;
            result.error_message = "Empty Content-Length";
            return result;
        }
        const auto [ptr, ec] =
            std::from_chars(cl_sv.data(), cl_sv.data() + cl_sv.size(), content_length);
        if (ec != std::errc{} || ptr != cl_sv.data() + cl_sv.size()) {
            result.status = ParseStatus::Error;
            result.error_message = "Invalid Content-Length";
            return result;
        }
        if (content_length > limits_.max_body_bytes) {
            result.status = ParseStatus::Error;
            result.error_message = "Body exceeds max_body_bytes";
            return result;
        }
    }

    // проверяем что в буфере уже лежит всё тело нужной длины
    const std::size_t available_body = buffer.size() - headers_total_size;
    if (available_body < content_length) {
        result.status = ParseStatus::NeedMore;
        return result;
    }

    req.body = std::string(buffer.substr(headers_total_size, content_length));

    result.status = ParseStatus::Complete;
    result.request = std::move(req);
    // отдаём вызывающему коду точное число байт чтобы он мог сдвинуть буфер под следующий запрос
    result.bytes_consumed = headers_total_size + content_length;
    return result;
}

}
