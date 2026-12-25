#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "http/http_parser.h"

namespace {

const std::string kGetHealth =
    "GET /health HTTP/1.1\r\n"
    "Host: localhost\r\n"
    "\r\n";

}  // namespace

TEST(HttpParser, SimpleGet) {
    const http::HttpRequestParser parser;
    const http::ParseResult r = parser.parse(kGetHealth);
    ASSERT_EQ(r.status, http::ParseStatus::Complete);
    EXPECT_EQ(r.request.method, "GET");
    EXPECT_EQ(r.request.path, "/health");
    EXPECT_EQ(r.request.version, "HTTP/1.1");
    EXPECT_EQ(r.bytes_consumed, kGetHealth.size());
}

TEST(HttpParser, QueryParametersAndHeaderCase) {
    const http::HttpRequestParser parser;
    const std::string raw =
        "GET /items?offset=10&limit=5&name=hello%20world HTTP/1.1\r\n"
        "hOsT: localhost\r\n"
        "\r\n";
    const http::ParseResult r = parser.parse(raw);
    ASSERT_EQ(r.status, http::ParseStatus::Complete);
    EXPECT_EQ(r.request.path, "/items");
    EXPECT_EQ(r.request.query_params.at("offset"), "10");
    EXPECT_EQ(r.request.query_params.at("limit"), "5");
    EXPECT_EQ(r.request.query_params.at("name"), "hello world");
    EXPECT_EQ(r.request.get_header("HOST").value_or(""), "localhost");
}

TEST(HttpParser, BodyAndBytesConsumed) {
    const http::HttpRequestParser parser;
    const std::string body = "{\"name\":\"test\",\"value\":5}";
    const std::string raw =
        "POST /items HTTP/1.1\r\n"
        "Host: x\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " +
        std::to_string(body.size()) +
        "\r\n"
        "\r\n" +
        body;
    const http::ParseResult r = parser.parse(raw);
    ASSERT_EQ(r.status, http::ParseStatus::Complete);
    EXPECT_EQ(r.request.method, "POST");
    EXPECT_EQ(r.request.body, body);
    EXPECT_EQ(r.bytes_consumed, raw.size());
}

TEST(HttpParser, TwoRequestsInOneBuffer) {
    const http::HttpRequestParser parser;
    const std::string second =
        "GET /items/1 HTTP/1.1\r\n"
        "Host: x\r\n"
        "\r\n";
    const std::string raw = kGetHealth + second;
    const http::ParseResult r1 = parser.parse(raw);
    ASSERT_EQ(r1.status, http::ParseStatus::Complete);
    EXPECT_EQ(r1.request.path, "/health");
    EXPECT_EQ(r1.bytes_consumed, kGetHealth.size());
    const http::ParseResult r2 = parser.parse(std::string_view(raw).substr(r1.bytes_consumed));
    ASSERT_EQ(r2.status, http::ParseStatus::Complete);
    EXPECT_EQ(r2.request.path, "/items/1");
}

TEST(HttpParser, SplitAcrossChunksNeedsMore) {
    const http::HttpRequestParser parser;
    const std::string raw =
        "POST /items HTTP/1.1\r\n"
        "Host: x\r\n"
        "Content-Length: 2\r\n"
        "\r\n"
        "{}";
    for (std::size_t n = 1; n < raw.size(); ++n) {
        const http::ParseResult r = parser.parse(std::string_view(raw).substr(0, n));
        EXPECT_EQ(r.status, http::ParseStatus::NeedMore) << "n=" << n;
    }
    const http::ParseResult full = parser.parse(raw);
    ASSERT_EQ(full.status, http::ParseStatus::Complete);
    EXPECT_EQ(full.request.body, "{}");
}

TEST(HttpParser, InvalidRequests) {
    const http::HttpRequestParser parser;
    const std::string bad[] = {
        "GET /health HTTP/1.1\r\n\r\n",                          // нет Host
        "hello\r\n\r\n",                                         // мусор
        "GET /health HTTP/2.0\r\nHost: x\r\n\r\n",               // плохая версия
        "GET /health HTTP/1.1\r\nHost: x\r\nBadHeader\r\n\r\n",  // нет двоеточия
        "GET /health HTTP/1.1\r\nHost: x\r\nContent-Length: abc\r\n\r\n",  // не число
    };
    for (const std::string& raw : bad) {
        EXPECT_EQ(parser.parse(raw).status, http::ParseStatus::Error) << raw;
    }
}

TEST(HttpParser, KeepAliveRules) {
    const http::HttpRequestParser parser;
    {
        const http::ParseResult r = parser.parse("GET /health HTTP/1.1\r\nHost: x\r\n\r\n");
        ASSERT_EQ(r.status, http::ParseStatus::Complete);
        EXPECT_TRUE(r.request.keep_alive());
    }
    {
        const http::ParseResult r =
            parser.parse("GET /health HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n");
        ASSERT_EQ(r.status, http::ParseStatus::Complete);
        EXPECT_FALSE(r.request.keep_alive());
    }
    {
        const http::ParseResult r = parser.parse("GET /health HTTP/1.0\r\nHost: x\r\n\r\n");
        ASSERT_EQ(r.status, http::ParseStatus::Complete);
        EXPECT_FALSE(r.request.keep_alive());
    }
    {
        const http::ParseResult r =
            parser.parse("GET /health HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n");
        ASSERT_EQ(r.status, http::ParseStatus::Complete);
        EXPECT_TRUE(r.request.keep_alive());
    }
}

TEST(HttpParser, HeaderTooLarge) {
    http::ParserLimits limits;
    limits.max_header_bytes = 64;
    limits.max_body_bytes = 16;
    const http::HttpRequestParser parser(limits);
    const std::string raw =
        "GET / HTTP/1.1\r\nHost: x\r\nX-Long: " + std::string(100, 'a') + "\r\n\r\n";
    EXPECT_EQ(parser.parse(raw).status, http::ParseStatus::Error);
}

TEST(HttpParser, BodyTooLarge) {
    http::ParserLimits limits;
    limits.max_header_bytes = 256;
    limits.max_body_bytes = 16;
    const http::HttpRequestParser parser(limits);
    const std::string raw =
        "POST /items HTTP/1.1\r\nHost: x\r\nContent-Length: 17\r\n\r\n" + std::string(17, 'x');
    EXPECT_EQ(parser.parse(raw).status, http::ParseStatus::Error);
}

TEST(HttpParser, EmptyBufferNeedsMore) {
    const http::HttpRequestParser parser;
    EXPECT_EQ(parser.parse("").status, http::ParseStatus::NeedMore);
}
