#pragma once

#include <cstddef>  // Для std::size_t  беззнаковый тип для размеров буферов длин строк и индексов
#include <optional>  // Для std::optional значение либо есть либо его нет
#include <string>
#include <string_view>  // Для std::string_view "окно" (указатель + длина) в чужую строку БЕЗ копирования памяти
#include <unordered_map>  // Для словаря ключ -> значение

namespace http {

// Структура одного распарсенного HTTP-запроса.
// Пример сырого запроса на входе:
// "POST /items?offset=0&limit=10 HTTP/1.1\r\n"
// "Host: localhost:8080\r\n"
// "Content-Length: 15\r\n"
// "\r\n"
// "{\"name\":\"test\"}"
struct HttpRequest {
    std::string method;  // считывает метод запроса с толщин в начале

    std::string raw_target;  // то чтл между методом и версией HTTP "/items?offset=0&limit=10"

    std::string path;  // путь ели смотреть этот же пример это /айтемс

    // Query-параметры из хвоста после '?': ключ -> значение.
    // Для "/items?offset=0&limit=10" здесь будут пары {"offset" -> "0"} и {"limit" -> "10"}.
    std::unordered_map<std::string, std::string> query_params;

    std::string version;  // версия протокола

    std::unordered_map<std::string, std::string> headers;  // заголовки

    std::string body;  // Тело запроса

    // Удобный поиск заголовка по имени в ЛЮБОМ регистре вернёт std::nullopt, если такого заголовка
    // в запросе не было.
    std::optional<std::string> get_header(std::string_view name) const;

    // Решает, нужно ли оставить TCP-соединение открытым после ответа (keep-alive) нужную чтобы
    // вместо того чтобы открывать новое TCP-соединение для каждой картинки, скрипта или запроса к
    // серверу, клиент и сервер используют одно открытое соединение для серии запросов и ответов В
    // HTTP/1.1 по умолчанию true, если явно не указано "Connection: close".
    bool keep_alive() const;
};

// три возможных итога попытки распарсить запрос из буфера:
enum class ParseStatus {  // енум это класс с перечислением значений
    NeedMore,  // В буфере пока не хватает байт (например, пришёл только кусок заголовков или не всё
               // тело)
    Complete,  // Один полный запрос успешно разобран! Можно забирать request и сдвигать буфер на
               // bytes_consumed
    Error  // Запрос кривой, нарушены лимиты или формат — соединение надо закрывать / отдавать 400
};

// результат работы функции parse().
struct ParseResult {
    ParseStatus status{ParseStatus::NeedMore};  // что именно произошло (по умолчанию NeedMore)
    HttpRequest request;  // заполняется только когда status == ParseStatus::Complete
    std::size_t bytes_consumed{
        0};  // сколько байт с начала буфера занял этот запрос (нужно для keep-alive) тк он стыкует
             // несколько запросов и каждому нужно знать где заканчивается предыдущий
    std::string error_message;  // пояснение ошибки (удобно для логов и отладки, когда status ==
                                // ParseStatus::Error)
};

// ограничения размеров чтобы клиент не забил всю оперативную память сервера
struct ParserLimits {
    std::size_t max_header_bytes{16 * 1024};  // максимум 16 КБ на стартовую строку + все заголовки
                                              // вместе с \r\n\r\n надо узнать может поменять
    std::size_t max_body_bytes{1024 * 1024};  // максимум 1 МБ на тело запроса (Content-Length)
};

class HttpRequestParser {
   public:
    // параметр типа ParserLimits (обычно структура с ограничениями вроде максимального размера
    // заголовков или тела запроса). Запись = {} означает значение по умолчанию: можно создать
    // парсер без аргументов
    explicit HttpRequestParser(
        ParserLimits limits = {});  // explicit — запрещает неявное преобразование типов.

    // метод пытается разобрать один HTTP-запрос с самого начала
    // в конце метод помечен как константный: вызов parse() не имеет права менять поля самого
    // объекта HttpRequestParser. То есть парсер работает как stateless (без внутреннего состояния
    // разбора между вызовами): все нужные данные он берёт из buffer и своих настроек limits_, а не
    // копит состояние внутри себя
    ParseResult parse(std::string_view buffer) const;

   private:
    ParserLimits
        limits_;  // поле, в котором хранится конфигурация лимитов, переданная в конструктор.
};

}  // namespace http
