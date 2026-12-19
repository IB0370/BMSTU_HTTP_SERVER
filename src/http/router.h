#pragma once

#include <string>

#include "http_parser.h"
#include "storage/storage.h"

namespace http {

// принимает запрос и хранилище и возвращает готовый http ответ
std::string handle_request(const HttpRequest& req, IStorage& storage);

}  // namespace http
