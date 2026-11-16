#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "http.h"
#include "check.h"

_Static_assert(SIZE_MAX == 18446744073709551615ULL,
               "Content-Length boundary tests assume a 64-bit size_t");

static enum http_parse_result parse_len(const char *text, size_t len, char *buf, size_t buf_size, struct http_request *req) {
    if (len + 1 > buf_size) {
        fprintf(stderr, "test bug: request text does not fit in buffer\n");
        return HTTP_PARSE_BAD_REQUEST;
    }

    memcpy(buf, text, len);
    buf[len] = '\0';

    return http_parse_request(buf, len, req);
}

static enum http_parse_result parse(const char *text, char *buf, size_t buf_size, struct http_request *req) {
    return parse_len(text, strlen(text), buf, buf_size, req);
}

static void test_minimal_request(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);

    if (result == HTTP_PARSE_OK) {
        CHECK(req.method == HTTP_METHOD_GET);
        CHECK(strcmp(req.target, "/") == 0);
        CHECK(req.version_minor == 1);
        CHECK(req.header_count == 1);
        if (req.header_count == 1) {
            CHECK(strcmp(req.headers[0].name, "Host") == 0);
            CHECK(strcmp(req.headers[0].value, "x") == 0);
        }
    }
}

static void test_garbage(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    result = parse("hello\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_header_lookup(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);

    if (result == HTTP_PARSE_OK) {
        const char *host = http_get_header(&req, "host");
        CHECK(host != NULL);
        if (host != NULL) {
            CHECK(strcmp(host, "x") == 0);
        }

        CHECK(http_get_header(&req, "Accept") == NULL);
    }

}

static void test_input_checks(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    static const char text[] = "GET / HTTP/1.1\r\nHost: x\0y\r\n\r\n";

    result = parse("GET / HTTP/1.1\r\nHost: x\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse_len(text, sizeof(text) - 1, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("\r\nGET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_methods(void) {
    static const struct {
        const char *name;
        enum http_method expected;
    } cases[] = {
        { "GET",     HTTP_METHOD_GET },
        { "HEAD",    HTTP_METHOD_HEAD },
        { "POST",    HTTP_METHOD_POST },
        { "PUT",     HTTP_METHOD_PUT },
        { "DELETE",  HTTP_METHOD_DELETE },
        { "CONNECT", HTTP_METHOD_CONNECT },
        { "OPTIONS", HTTP_METHOD_OPTIONS },
        { "TRACE",   HTTP_METHOD_TRACE },
        { "PATCH",   HTTP_METHOD_PATCH },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "%s / HTTP/1.1\r\nHost: x\r\n\r\n", cases[i].name);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == HTTP_PARSE_OK);
        CHECK(req.method == cases[i].expected);

        if (result != HTTP_PARSE_OK || req.method != cases[i].expected) {
            fprintf(stderr, " (method was %s)\n", cases[i].name);
        }
    }

    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    result = parse("BREW / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.method == HTTP_METHOD_UNKNOWN);
    if (result == HTTP_PARSE_OK) {
        CHECK(strcmp(req.method_str, "BREW") == 0);
    }

    result = parse("get / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.method == HTTP_METHOD_UNKNOWN);
    if (result == HTTP_PARSE_OK) {
        CHECK(strcmp(req.method_str, "get") == 0);
    }

    result = parse("GE(T / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("G/T / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("GE\tT / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("G\xc3\x89T / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_targets(void) {
    static const struct {
        const char *target;
        enum http_parse_result expected;
    } cases[] = {
        /* valid */
        { "/",                      HTTP_PARSE_OK },
        { "/a/b/c.html",            HTTP_PARSE_OK },
        { "/search?q=hello&page=2", HTTP_PARSE_OK },
        { "/a%20b",                 HTTP_PARSE_OK },
        { "/~user/file",            HTTP_PARSE_OK },
        /* invalid */
        { "index.html",             HTTP_PARSE_BAD_REQUEST },
        { "http://example.com/",    HTTP_PARSE_BAD_REQUEST },
        { "*",                      HTTP_PARSE_BAD_REQUEST },
        { "/a\tb",                  HTTP_PARSE_BAD_REQUEST },
        { "/a\x01" "b",             HTTP_PARSE_BAD_REQUEST },
        { "/a\x7f",                 HTTP_PARSE_BAD_REQUEST },
        { "/caf\xc3\xa9",           HTTP_PARSE_BAD_REQUEST },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET %s HTTP/1.1\r\nHost: x\r\n\r\n", cases[i].target);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result == HTTP_PARSE_OK && cases[i].expected == HTTP_PARSE_OK) {
            CHECK(strcmp(req.target, cases[i].target) == 0);
        }

        if (result != cases[i].expected) {
            fprintf(stderr, " (target was \"%s\")\n", cases[i].target);
        }
    }

    char path[HTTP_MAX_TARGET_LEN + 2];
    char text[2048];
    char buf[2048];
    struct http_request req;
    enum http_parse_result result;

    memset(path, 'a', HTTP_MAX_TARGET_LEN - 1);
    path[HTTP_MAX_TARGET_LEN - 1] = '\0';

    snprintf(text, sizeof(text), "GET /%s HTTP/1.1\r\nHost: x\r\n\r\n", path);
    result = parse(text, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    if (result == HTTP_PARSE_OK) {
        CHECK(strlen(req.target) == HTTP_MAX_TARGET_LEN);
    }

    memset(path, 'a', HTTP_MAX_TARGET_LEN);
    path[HTTP_MAX_TARGET_LEN] = '\0';

    snprintf(text, sizeof(text), "GET /%s HTTP/1.1\r\nHost: x\r\n\r\n", path);
    result = parse(text, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_URI_TOO_LONG);

    memset(path, 'a', HTTP_MAX_TARGET_LEN + 1);
    path[HTTP_MAX_TARGET_LEN + 1] = '\0';

    snprintf(text, sizeof(text), "GET %s HTTP/1.1\r\nHost: x\r\n\r\n", path);
    result = parse(text, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_URI_TOO_LONG);
}

static void test_versions(void) {
    static const struct {
        const char *version;
        enum http_parse_result expected;
        int minor;
    } cases[] = {
        { "HTTP/1.1",  HTTP_PARSE_OK, 1 },
        { "HTTP/1.0",  HTTP_PARSE_OK, 0 },
        /* 505: well-formed, unsupported */
        { "HTTP/2.0",  HTTP_PARSE_VERSION_NOT_SUPPORTED, 0 },
        { "HTTP/1.2",  HTTP_PARSE_VERSION_NOT_SUPPORTED, 0 },
        { "HTTP/0.9",  HTTP_PARSE_VERSION_NOT_SUPPORTED, 0 },
        { "HTTP/9.9",  HTTP_PARSE_VERSION_NOT_SUPPORTED, 0 },
        /* 400: not a valid version */
        { "http/1.1",  HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTPS/1.1", HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTP/1.10", HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTP/1",    HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTP/11",   HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTP/a.b",  HTTP_PARSE_BAD_REQUEST, 0 },
        { "HTTP/1.1x", HTTP_PARSE_BAD_REQUEST, 0 },
    };

    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET / %s\r\nHost: x\r\n\r\n", cases[i].version);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result == HTTP_PARSE_OK && cases[i].expected == HTTP_PARSE_OK) {
            CHECK(req.version_minor == cases[i].minor);
        }

        if (result != cases[i].expected) {
            fprintf(stderr, " (version was \"%s\")\n", cases[i].version);
        }
    }

    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    /* a third space puts "HTTP/1.1 x" in the version */
    result = parse("GET / HTTP/1.1 x\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    /* a bare \n makes the request line run into the next line */
    result = parse("GET / HTTP/1.1\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_headers(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    /* no headers: the first line after the request line is the blank one */
    result = parse("GET / HTTP/1.0\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.header_count == 0);

    /* anything after the blank line is rejected */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\nextra\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    /* two requests in one buffer (request smuggling) */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n"
                   "GET /admin HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("GET / HTTP/1.1\r\nHost x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    result = parse("GET / HTTP/1.1\r\n"
                   "Host: localhost:8080\r\n"
                   "User-Agent: curl/8.5.0\r\n"
                   "Accept: */*\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.header_count == 3);
    if (req.header_count == 3) {
        CHECK(strcmp(req.headers[0].name, "Host") == 0);
        CHECK(strcmp(req.headers[0].value, "localhost:8080") == 0);
        CHECK(strcmp(req.headers[1].name, "User-Agent") == 0);
        CHECK(strcmp(req.headers[2].name, "Accept") == 0);
        CHECK(strcmp(req.headers[2].value, "*/*") == 0);
    }

    result = parse("GET / HTTP/1.0\r\nX-Empty:\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    if (result == HTTP_PARSE_OK && req.header_count == 1) {
        CHECK(strcmp(req.headers[0].value, "") == 0);
    }
}

static void test_header_names(void) {
    static const struct {
        const char *line;
        enum http_parse_result expected;
    } cases[] = {
        /* valid */
        { "X-Custom-Header: v", HTTP_PARSE_OK },
        { "x-lowercase: v",     HTTP_PARSE_OK },
        { "A: v",               HTTP_PARSE_OK },
        { "X_Under.Dot~: v",    HTTP_PARSE_OK },
        { "!#$%&'*+-.^_`|~: v", HTTP_PARSE_OK },
        /* invalid */
        { ": v",                HTTP_PARSE_BAD_REQUEST },
        { "Host : v",           HTTP_PARSE_BAD_REQUEST },
        { "Host\t: v",          HTTP_PARSE_BAD_REQUEST },
        { " Host: v",           HTTP_PARSE_BAD_REQUEST },
        { "\tHost: v",          HTTP_PARSE_BAD_REQUEST },
        { "Ho st: v",           HTTP_PARSE_BAD_REQUEST },
        { "Ho(st: v",           HTTP_PARSE_BAD_REQUEST },
        { "Ho/st: v",           HTTP_PARSE_BAD_REQUEST },
        { "Ho\"st: v",          HTTP_PARSE_BAD_REQUEST },
        { "Ho\xc3\xa9st: v",    HTTP_PARSE_BAD_REQUEST },
    };

    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET / HTTP/1.0\r\n%s\r\n\r\n", cases[i].line);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result != cases[i].expected) {
            fprintf(stderr, " (line was \"%s\")\n", cases[i].line);
        }
    }

    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    result = parse("GET / HTTP/1.1\r\nHost: x\r\n more: stuff\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_header_values(void) {
    static const struct {
        const char *line;
        const char *value;
    } cases[] = {
        { "X-A: hello",         "hello" },
        { "X-A:hello",          "hello" },
        { "X-A:   hello  ",     "hello" },
        { "X-A:\thello\t",      "hello" },
        { "X-A: \t hello \t ",  "hello" },
        { "X-A: a b c",         "a b c" },
        { "X-A: a\tb   ",       "a\tb" },
        { "X-A:",               "" },
        { "X-A:   ",            "" },
        { "X-A:\t\t",           "" },
        { "X-A: x",             "x" },
    };

    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET / HTTP/1.0\r\n%s\r\n\r\n", cases[i].line);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == HTTP_PARSE_OK);
        CHECK(req.header_count == 1);

        int ok = (result == HTTP_PARSE_OK && req.header_count == 1);
        if (ok) {
            CHECK(strcmp(req.headers[0].value, cases[i].value) == 0);
        }

        if (!ok || strcmp(req.headers[0].value, cases[i].value) != 0) {
            fprintf(stderr, " (line was \"%s\")\n", cases[i].line);
        }
    }
}

static void test_header_value_chars(void) {
    static const struct {
        const char *line;
        enum http_parse_result expected;
    } cases[] = {
        /* valid */
        { "X-A: hello world",               HTTP_PARSE_OK },
        { "X-A: a\tb",                      HTTP_PARSE_OK },
        { "X-A: !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", HTTP_PARSE_OK },
        { "X-A: caf\xc3\xa9",               HTTP_PARSE_OK },
        { "X-A: \x80\xff",                  HTTP_PARSE_OK },
        /* invalid */
        { "X-A: a\x01" "b",                 HTTP_PARSE_BAD_REQUEST },
        { "X-A: a\x1f" "b",                 HTTP_PARSE_BAD_REQUEST },
        { "X-A: a\x7f",                     HTTP_PARSE_BAD_REQUEST },
        { "X-A: a\rb",                      HTTP_PARSE_BAD_REQUEST },
        { "X-A: a\nb",                      HTTP_PARSE_BAD_REQUEST },
        { "X-A: a\x0b" "b",                 HTTP_PARSE_BAD_REQUEST },
    };

    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET / HTTP/1.0\r\n%s\r\n\r\n", cases[i].line);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result != cases[i].expected) {
            fprintf(stderr, " (line was \"%s\")\n", cases[i].line);
        }
    }
}

static void build_headers(char *text, size_t size, size_t n) {
    size_t pos = 0;

    pos += (size_t)snprintf(text + pos, size - pos, "GET / HTTP/1.0\r\n");
    for (size_t i = 0; i < n; i ++) {
        pos += (size_t)snprintf(text + pos, size - pos, "X-%zu: v\r\n", i);
    }
    snprintf(text + pos, size - pos, "\r\n");
}

static void test_header_limit(void) {
    char text[4096];
    char buf[4096];
    struct http_request req;
    enum http_parse_result result;

    /* exactly the limit */
    build_headers(text, sizeof(text), HTTP_MAX_HEADERS);
    result = parse(text, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.header_count == HTTP_MAX_HEADERS);

    /* one more than the limit */
    build_headers(text, sizeof(text), HTTP_MAX_HEADERS + 1);
    result = parse(text, buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_TOO_MANY_HEADERS);
}

static void test_header_lookup_cases(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;
    const char *v;

    /* --- different capitalization of the same name */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);

    if (result == HTTP_PARSE_OK) {
        static const char *names[] = { "Host", "host", "HOST", "hOsT" };
        const size_t count = sizeof(names) / sizeof(names[0]);

        for (size_t i = 0; i < count; i++) {
            v = http_get_header(&req, names[i]);
            CHECK(v != NULL);
            if (v != NULL) {
                CHECK(strcmp(v, "x") == 0);
            } else {
                fprintf(stderr, " (looked up \"%s\")\n", names[i]);
            }
        }

        /* --- names that are close, but not the same --- */
        CHECK(http_get_header(&req, "Hos") == NULL);
        CHECK(http_get_header(&req, "Hostx") == NULL);
        CHECK(http_get_header(&req, "X-Host") == NULL);
        CHECK(http_get_header(&req, "") == NULL);
    }

    /* --- duplicates: the first one wins --- */
    result = parse("GET / HTTP/1.0\r\n"
                   "X-A: first\r\n"
                   "X-A: second\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    if (result == HTTP_PARSE_OK) {
        v = http_get_header(&req, "X-A");
        CHECK(v != NULL);
        if (v != NULL) {
            CHECK(strcmp(v, "first") == 0);
        }
    }
    
    /* --- a header that isn't first --- */
    result = parse("GET / HTTP/1.1\r\n"
                   "Host: localhost:8080\r\n"
                   "User-Agent: curl/8.5.0\r\n"
                   "Accept: */*\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    if (result == HTTP_PARSE_OK) {
        v = http_get_header(&req, "accept");
        CHECK(v != NULL);
        if (v != NULL) {
            CHECK(strcmp(v, "*/*") == 0);
        }
    }

    /* --- no headers at all */
    result = parse("GET / HTTP/1.0\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    if (result == HTTP_PARSE_OK) {
        CHECK(http_get_header(&req, "Host") == NULL);
    }
}

static void test_request_rules(void) {
    static const struct {
        const char *text;
        enum http_parse_result expected;
    } cases[] = {
        { "GET / HTTP/1.1\r\nHost: x\r\n\r\n",                HTTP_PARSE_OK },
        { "GET / HTTP/1.1\r\n\r\n",                           HTTP_PARSE_BAD_REQUEST },
        { "GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n",     HTTP_PARSE_BAD_REQUEST },
        { "GET / HTTP/1.1\r\nHost: a\r\nhost: b\r\n\r\n",     HTTP_PARSE_BAD_REQUEST },
        { "GET / HTTP/1.1\r\nHost:\r\n\r\n",                  HTTP_PARSE_OK },
        { "GET / HTTP/1.1\r\nX-A: v\r\n\r\n",                 HTTP_PARSE_BAD_REQUEST },
        { "GET / HTTP/1.0\r\n\r\n",                           HTTP_PARSE_OK },
        { "GET / HTTP/1.0\r\nHost: x\r\n\r\n",                HTTP_PARSE_OK },
        { "GET / HTTP/1.0\r\nHost: a\r\nHost: b\r\n\r\n",     HTTP_PARSE_BAD_REQUEST },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        result = parse(cases[i].text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result != cases[i].expected) {
            fprintf(stderr, " (case %zu)\n", i);
        }
    }
}

static void test_content_length(void) {
    static const struct {
        const char *value;
        enum http_parse_result expected;
        size_t length;
    } cases[] = {
        { "0",                        HTTP_PARSE_OK, 0 },
        { "42",                       HTTP_PARSE_OK, 42 },
        { "007",                      HTTP_PARSE_OK, 7 },
        { "  42  ",                   HTTP_PARSE_OK, 42 },
        { "18446744073709551615",     HTTP_PARSE_OK, SIZE_MAX },
        { "",                         HTTP_PARSE_BAD_REQUEST, 0 },
        { "abc",                      HTTP_PARSE_BAD_REQUEST, 0 },
        { "-1",                       HTTP_PARSE_BAD_REQUEST, 0 },
        { "+5",                       HTTP_PARSE_BAD_REQUEST, 0 },
        { "4 2",                      HTTP_PARSE_BAD_REQUEST, 0 },
        { "4,2",                      HTTP_PARSE_BAD_REQUEST, 0 },
        { "0x10",                     HTTP_PARSE_BAD_REQUEST, 0 },
        { "18446744073709551616",     HTTP_PARSE_BAD_REQUEST, 0 },
        { "99999999999999999999999",  HTTP_PARSE_BAD_REQUEST, 0 },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char text[256];
        char buf[1024];
        struct http_request req;
        enum http_parse_result result;

        snprintf(text, sizeof(text), "GET / HTTP/1.1\r\nHost: x\r\nContent-Length: %s\r\n\r\n", cases[i].value);

        result = parse(text, buf, sizeof(buf), &req);
        CHECK(result == cases[i].expected);

        if (result == HTTP_PARSE_OK && cases[i].expected == HTTP_PARSE_OK) {
            CHECK(req.has_content_length == 1);
            CHECK(req.content_length == cases[i].length);
        }

        if (result != cases[i].expected) {
            fprintf(stderr, " (value was \"%s\")\n", cases[i].value);
        }
    }

    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    /* no Content_Length: the flag stays 0 */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_content_length == 0);

    /* the name is case-insensitive */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\ncontent-length: 5\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_content_length == 1);
    CHECK(req.content_length == 5);

    /* duplicate with the same value */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);

    /* duplicate with different values */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_BAD_REQUEST);
}

static void test_transfer_encoding(void) {
    char buf[1024];
    struct http_request req;
    enum http_parse_result result;

    /* --- accepted: Transfer-Encoding alone --- */
    result = parse("GET / HTTP/1.1\r\n"
                   "Host: x\r\n"
                   "Transfer-Encoding: chunked\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_transfer_encoding == 1);
    CHECK(req.has_content_length == 0);

    /* --- accepted: lowercase name --- */
    result = parse("GET / HTTP/1.1\r\n"
                   "Host: x\r\n"
                   "transfer-encoding: chunked\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_transfer_encoding == 1);

    /* --- accepted: more than one Transfer-Encoding header --- */
    result = parse("GET / HTTP/1.1\r\n"
                   "Host: x\r\n"
                   "Transfer-Encoding: gzip\r\n"
                   "Transfer-Encoding: chunked\r\n"
                   "\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_transfer_encoding == 1);

    /* --- accepted: neither header, both flags stay 0 --- */
    result = parse("GET / HTTP/1.1\r\nHost: x\r\n\r\n", buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_transfer_encoding == 0);
    CHECK(req.has_content_length == 0);

    /* --- accepted: HTTP/1.0 with Content-Length (only TE is banned in 1.0) --- */
    result = parse("GET / HTTP/1.0\r\nContent-Length: 5\r\n\r\n",
                   buf, sizeof(buf), &req);
    CHECK(result == HTTP_PARSE_OK);
    CHECK(req.has_content_length == 1);
    CHECK(req.content_length == 5);

    /* --- rejected: ambiguous or invalid body framing --- */
    static const char *rejected[] = {
        /* Content-Length first, then Transfer-Encoding */
        "GET / HTTP/1.1\r\n"
        "Host: x\r\n"
        "Content-Length: 5\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n",

        /* Transfer-Encoding first, then Content-Length */
        "GET / HTTP/1.1\r\n"
        "Host: x\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Content-Length: 5\r\n"
        "\r\n",

        /* different capitalizations of both */
        "GET / HTTP/1.1\r\n"
        "Host: x\r\n"
        "content-length: 5\r\n"
        "TRANSFER-ENCODING: chunked\r\n"
        "\r\n",

        /* Transfer-Encoding in HTTP/1.0 */
        "GET / HTTP/1.0\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n",
    };
    const size_t count = sizeof(rejected) / sizeof(rejected[0]);

    for (size_t i = 0; i < count; i++) {
        result = parse(rejected[i], buf, sizeof(buf), &req);
        CHECK(result == HTTP_PARSE_BAD_REQUEST);
        if (result != HTTP_PARSE_BAD_REQUEST) {
            fprintf(stderr, "  (rejected case %zu)\n", i);
        }
    }
}

static void test_status_codes(void) {
    static const struct {
        int status;
        const char *phrase;
    } phrases[] = {
        { 200, "OK" },
        { 400, "Bad Request" },
        { 403, "Forbidden" },
        { 404, "Not Found" },
        { 405, "Method Not Allowed" },
        { 408, "Request Timeout" },
        { 413, "Content Too Large" },
        { 414, "URI Too Long" },
        { 431, "Request Header Fields Too Large" },
        { 500, "Internal Server Error" },
        { 501, "Not Implemented" },
        { 505, "HTTP Version Not Supported" },
        { 418, "Unknown" },
        { 0,   "Unknown" },
        { -1,  "Unknown" },
    };
    const size_t phrase_count = sizeof(phrases) / sizeof(phrases[0]);

    for (size_t i = 0; i < phrase_count; i++) {
        const char *p = http_reason_phrase(phrases[i].status);
        CHECK(p != NULL);
        if (p != NULL) {
            CHECK(strcmp(p, phrases[i].phrase) == 0);
        }
        if (p == NULL || strcmp(p, phrases[i].phrase) != 0) {
            fprintf(stderr, "  (status was %d)\n", phrases[i].status);
        }
    }

    static const struct {
        enum http_parse_result result;
        int status;
    } statuses[] = {
        { HTTP_PARSE_OK,                    200 },
        { HTTP_PARSE_BAD_REQUEST,           400 },
        { HTTP_PARSE_URI_TOO_LONG,          414 },
        { HTTP_PARSE_TOO_MANY_HEADERS,      431 },
        { HTTP_PARSE_VERSION_NOT_SUPPORTED, 505 },
    };
    const size_t status_count = sizeof(statuses) / sizeof(statuses[0]);

    for (size_t i = 0; i < status_count; i++) {
        CHECK(http_status_for_parse_result(statuses[i].result) ==
              statuses[i].status);
    }
}

static void test_connection_has(void) {
    static const struct {
        const char *text;
        const char *option;
        int expected;
    } cases[] = {
        { "GET / HTTP/1.0\r\n\r\n",                                     "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: close\r\n\r\n",                "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: Close\r\n\r\n",                "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: CLOSE\r\n\r\n",                "close", 1 },
        { "GET / HTTP/1.0\r\nconnection: close\r\n\r\n",                "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n",           "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive, close\r\n\r\n",    "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: close, Upgrade\r\n\r\n",       "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: Upgrade,close\r\n\r\n",        "close", 1 },
        { "GET / HTTP/1.0\r\nConnection:    close   \r\n\r\n",          "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive ,  close , TE\r\n\r\n", "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive,\tclose\r\n\r\n",   "close", 1 },
        { "GET / HTTP/1.0\r\nConnection: ,,close,,\r\n\r\n",            "close", 1 },
        { "GET / HTTP/1.0\r\nConnection:\r\n\r\n",                      "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: ,\r\n\r\n",                    "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: closed\r\n\r\n",               "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: xclose\r\n\r\n",               "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: close-ish\r\n\r\n",            "close", 0 },
        { "GET / HTTP/1.0\r\nConnection: clo se\r\n\r\n",               "close", 0 },
        { "GET / HTTP/1.0\r\nX-Connection: close\r\n\r\n",              "close", 0 },
        { "GET / HTTP/1.0\r\n"
          "Connection: keep-alive\r\n"
          "Connection: close\r\n"
          "\r\n",                                                       "close", 1 },
        /* the option is a parameter */
        { "GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n",           "keep-alive", 1 },
        { "GET / HTTP/1.0\r\nConnection: close\r\n\r\n",                "keep-alive", 0 },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char buf[1024];
        struct http_request req;
        enum http_parse_result result = parse(cases[i].text, buf, sizeof(buf), &req);

        CHECK(result == HTTP_PARSE_OK);
        if (result != HTTP_PARSE_OK) {
            fprintf(stderr, "  (case %zu did not parse)\n", i);
            continue;
        }

        int got = http_connection_has(&req, cases[i].option);
        CHECK(got == cases[i].expected);
        if (got != cases[i].expected) {
            fprintf(stderr, "  (case %zu, option \"%s\")\n", i, cases[i].option);
        }
    }
}

static void test_wants_keep_alive(void) {
    static const struct {
        const char *text;
        int expected;
    } cases[] = {
        /* HTTP/1.1: open unless "close" */
        { "GET / HTTP/1.1\r\nHost: x\r\n\r\n",                              1 },
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n",         0 },
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: Close\r\n\r\n",         0 },
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: keep-alive\r\n\r\n",    1 },
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: Upgrade\r\n\r\n",       1 },
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: closed\r\n\r\n",        1 },
        /* HTTP/1.0: closed unless "keep-alive" */
        { "GET / HTTP/1.0\r\n\r\n",                                         0 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n",               1 },
        { "GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n",               1 },
        { "GET / HTTP/1.0\r\nConnection: close\r\n\r\n",                    0 },
        /* "close" always wins */
        { "GET / HTTP/1.1\r\nHost: x\r\nConnection: keep-alive, close\r\n\r\n", 0 },
        { "GET / HTTP/1.0\r\nConnection: keep-alive, close\r\n\r\n",        0 },
        { "GET / HTTP/1.0\r\n"
          "Connection: keep-alive\r\n"
          "Connection: close\r\n"
          "\r\n",                                                           0 },
    };
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < count; i++) {
        char buf[1024];
        struct http_request req;
        enum http_parse_result result = parse(cases[i].text, buf, sizeof(buf), &req);

        CHECK(result == HTTP_PARSE_OK);
        if (result != HTTP_PARSE_OK) {
            fprintf(stderr, "  (case %zu did not parse)\n", i);
            continue;
        }

        int got = http_wants_keep_alive(&req);
        CHECK(got == cases[i].expected);
        if (got != cases[i].expected) {
            fprintf(stderr, "  (case %zu)\n", i);
        }
    }
}

int main(void) {
    test_minimal_request();
    test_garbage();
    test_header_lookup();
    test_input_checks();
    test_methods();
    test_targets();
    test_versions();
    test_headers();
    test_header_names();
    test_header_values();
    test_header_value_chars();
    test_header_limit();
    test_header_lookup_cases();
    test_request_rules();
    test_content_length();
    test_transfer_encoding();
    test_status_codes();
    test_connection_has();
    test_wants_keep_alive();

    return CHECK_SUMMARY();
}