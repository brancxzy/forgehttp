/*
 * test_main.c — ForgeHTTP test suite
 *
 * Tests covering:
 *   - URL decoding
 *   - HTTP request parsing
 *   - HTTP response building / serialization
 *   - Router pattern matching (exact, wildcard, params)
 *   - MIME type detection
 *   - Method / status helpers
 */

#include <assert.h>
#include "common.h"
#include "http.h"
#include "router.h"
#include "static.h"

log_level_t g_log_level = LOG_ERROR;  /* silence logs during tests */

static int tests_run    = 0;
static int tests_passed = 0;

#define TEST(name) \
    do { \
        printf("  [%2d] %-55s ", ++tests_run, name); \
        fflush(stdout); \
    } while (0)

#define PASS() \
    do { \
        tests_passed++; \
        printf("PASS\n"); \
    } while (0)

/* ─── Test 1: URL decoding ──────────────────────────────────────────────── */

static void test_url_decode(void) {
    TEST("URL decode: basic percent-encoding");

    char out[256];
    url_decode(out, "hello%20world", sizeof(out));
    assert(strcmp(out, "hello world") == 0);

    url_decode(out, "foo%2Fbar%3Fbaz", sizeof(out));
    assert(strcmp(out, "foo/bar?baz") == 0);

    url_decode(out, "no+spaces+here", sizeof(out));
    assert(strcmp(out, "no spaces here") == 0);

    url_decode(out, "plain", sizeof(out));
    assert(strcmp(out, "plain") == 0);

    PASS();
}

/* ─── Test 2: Method conversion ─────────────────────────────────────────── */

static void test_methods(void) {
    TEST("HTTP method: string <-> enum conversion");

    assert(str_to_method("GET", 3) == METHOD_GET);
    assert(str_to_method("POST", 4) == METHOD_POST);
    assert(str_to_method("DELETE", 6) == METHOD_DELETE);
    assert(str_to_method("BOGUS", 5) == METHOD_UNKNOWN);

    assert(strcmp(method_to_str(METHOD_GET), "GET") == 0);
    assert(strcmp(method_to_str(METHOD_POST), "POST") == 0);
    assert(strcmp(method_to_str(METHOD_UNKNOWN), "UNKNOWN") == 0);

    PASS();
}

/* ─── Test 3: Status reason phrases ─────────────────────────────────────── */

static void test_status_reasons(void) {
    TEST("HTTP status: reason phrases");

    assert(strcmp(status_reason(STATUS_200), "OK") == 0);
    assert(strcmp(status_reason(STATUS_404), "Not Found") == 0);
    assert(strcmp(status_reason(STATUS_500), "Internal Server Error") == 0);
    assert(strcmp(status_reason(STATUS_301), "Moved Permanently") == 0);

    PASS();
}

/* ─── Test 4: Parse simple GET request ──────────────────────────────────── */

static void test_parse_get(void) {
    TEST("HTTP parse: simple GET request");

    const char *raw =
        "GET /index.html HTTP/1.1\r\n"
        "Host: localhost:8080\r\n"
        "User-Agent: TestClient/1.0\r\n"
        "Accept: text/html\r\n"
        "Connection: keep-alive\r\n"
        "\r\n";

    http_request_t req;
    http_result_t rc = http_parse_request((const uint8_t *)raw, strlen(raw), &req);
    assert(rc == HTTP_OK);
    assert(req.method == METHOD_GET);
    assert(strcmp(req.path, "/index.html") == 0);
    assert(strcmp(req.version, "HTTP/1.1") == 0);
    assert(req.num_headers == 4);
    assert(req.keep_alive == true);

    const char *host = http_request_header(&req, "Host");
    assert(host != NULL);
    assert(strcmp(host, "localhost:8080") == 0);

    /* Case-insensitive header lookup */
    const char *ua = http_request_header(&req, "user-agent");
    assert(ua != NULL);
    assert(strcmp(ua, "TestClient/1.0") == 0);

    http_request_free(&req);
    PASS();
}

/* ─── Test 5: Parse request with query string ───────────────────────────── */

static void test_parse_query(void) {
    TEST("HTTP parse: request with query string");

    const char *raw =
        "GET /search?q=hello+world&page=2 HTTP/1.1\r\n"
        "Host: example.com\r\n"
        "\r\n";

    http_request_t req;
    assert(http_parse_request((const uint8_t *)raw, strlen(raw), &req) == HTTP_OK);
    assert(strcmp(req.path, "/search") == 0);
    assert(strcmp(req.query, "q=hello+world&page=2") == 0);

    http_request_free(&req);
    PASS();
}

/* ─── Test 6: Parse POST with body ──────────────────────────────────────── */

static void test_parse_post(void) {
    TEST("HTTP parse: POST with Content-Length body");

    const char *raw =
        "POST /api/data HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 27\r\n"
        "Connection: close\r\n"
        "\r\n"
        "{\"name\":\"test\",\"value\":42}";

    http_request_t req;
    assert(http_parse_request((const uint8_t *)raw, strlen(raw), &req) == HTTP_OK);
    assert(req.method == METHOD_POST);
    assert(req.content_length == 27);
    assert(req.body != NULL);
    assert(req.body_len > 0);
    assert(req.keep_alive == false);  /* Connection: close */

    http_request_free(&req);
    PASS();
}

/* ─── Test 7: Parse HTTP/1.0 (no keep-alive by default) ─────────────────── */

static void test_parse_http10(void) {
    TEST("HTTP parse: HTTP/1.0 defaults to Connection: close");

    const char *raw =
        "GET / HTTP/1.0\r\n"
        "Host: localhost\r\n"
        "\r\n";

    http_request_t req;
    assert(http_parse_request((const uint8_t *)raw, strlen(raw), &req) == HTTP_OK);
    assert(req.keep_alive == false);  /* HTTP/1.0 default */

    http_request_free(&req);
    PASS();
}

/* ─── Test 8: Find headers end ──────────────────────────────────────────── */

static void test_headers_end(void) {
    TEST("HTTP parse: find end of headers (\\r\\n\\r\\n)");

    const char *partial = "GET / HTTP/1.1\r\nHost: test\r\n";
    assert(http_find_headers_end((const uint8_t *)partial, strlen(partial)) == 0);

    const char *complete = "GET / HTTP/1.1\r\nHost: test\r\n\r\nbody";
    size_t end = http_find_headers_end((const uint8_t *)complete, strlen(complete));
    assert(end > 0);
    assert(end == (size_t)(strstr(complete, "\r\n\r\n") - complete + 4));

    PASS();
}

/* ─── Test 9: Response building ─────────────────────────────────────────── */

static void test_response_build(void) {
    TEST("HTTP response: build and serialize");

    http_response_t res;
    http_response_init(&res);
    http_response_set_status(&res, STATUS_200);
    http_response_set_header(&res, "X-Custom", "test-value");
    http_response_set_body_str(&res, "Hello, World!", "text/plain");

    size_t len;
    uint8_t *buf = http_response_serialize(&res, &len);
    assert(buf != NULL);
    assert(len > 0);

    /* Check status line */
    assert(strstr((char *)buf, "HTTP/1.1 200 OK\r\n") == (char *)buf);

    /* Check custom header */
    assert(strstr((char *)buf, "X-Custom: test-value\r\n") != NULL);

    /* Check body */
    assert(strstr((char *)buf, "Hello, World!") != NULL);

    /* Check Content-Length */
    assert(strstr((char *)buf, "Content-Length: 13\r\n") != NULL);

    free(buf);
    http_response_free(&res);
    PASS();
}

/* ─── Test 10: Error response ───────────────────────────────────────────── */

static void test_error_response(void) {
    TEST("HTTP response: error page generation");

    http_response_t res;
    http_response_init(&res);
    http_response_error(&res, STATUS_404);

    assert(res.status == STATUS_404);
    assert(res.body != NULL);
    assert(strstr((char *)res.body, "404") != NULL);
    assert(strstr((char *)res.body, "Not Found") != NULL);

    http_response_free(&res);
    PASS();
}

/* ─── Test 11: Router exact match ───────────────────────────────────────── */

static void dummy_handler(const http_request_t *req, const path_params_t *params,
                           http_response_t *res, void *user_data) {
    (void)req; (void)params; (void)res; (void)user_data;
}

static void test_router_exact(void) {
    TEST("Router: exact path matching");

    router_t r;
    router_init(&r);
    ROUTE_GET(&r, "/api/status", dummy_handler, NULL);
    ROUTE_POST(&r, "/api/data", dummy_handler, NULL);

    route_handler_t h;
    path_params_t p;
    void *ud;

    /* Match GET /api/status */
    assert(router_match(&r, METHOD_GET, "/api/status", &h, &p, &ud) == true);

    /* Don't match POST /api/status */
    assert(router_match(&r, METHOD_POST, "/api/status", &h, &p, &ud) == false);

    /* Match POST /api/data */
    assert(router_match(&r, METHOD_POST, "/api/data", &h, &p, &ud) == true);

    /* No match for unknown path */
    assert(router_match(&r, METHOD_GET, "/api/unknown", &h, &p, &ud) == false);

    PASS();
}

/* ─── Test 12: Router path parameters ───────────────────────────────────── */

static void test_router_params(void) {
    TEST("Router: path parameter extraction (:id)");

    router_t r;
    router_init(&r);
    ROUTE_GET(&r, "/users/:id", dummy_handler, NULL);
    ROUTE_GET(&r, "/users/:id/posts/:post_id", dummy_handler, NULL);

    route_handler_t h;
    path_params_t p;
    void *ud;

    /* Single param */
    assert(router_match(&r, METHOD_GET, "/users/42", &h, &p, &ud) == true);
    assert(p.num_params == 1);
    assert(strcmp(params_get(&p, "id"), "42") == 0);

    /* Multiple params */
    assert(router_match(&r, METHOD_GET, "/users/7/posts/123", &h, &p, &ud) == true);
    assert(p.num_params == 2);
    assert(strcmp(params_get(&p, "id"), "7") == 0);
    assert(strcmp(params_get(&p, "post_id"), "123") == 0);

    PASS();
}

/* ─── Test 13: Router wildcard matching ─────────────────────────────────── */

static void test_router_wildcard(void) {
    TEST("Router: wildcard matching (/static/*)");

    router_t r;
    router_init(&r);
    ROUTE_GET(&r, "/static/*", dummy_handler, NULL);

    route_handler_t h;
    path_params_t p;
    void *ud;

    assert(router_match(&r, METHOD_GET, "/static/css/style.css", &h, &p, &ud) == true);
    assert(router_match(&r, METHOD_GET, "/static/js/app.js", &h, &p, &ud) == true);
    assert(router_match(&r, METHOD_GET, "/other/path", &h, &p, &ud) == false);

    PASS();
}

/* ─── Test 14: Router ANY method ────────────────────────────────────────── */

static void test_router_any_method(void) {
    TEST("Router: METHOD_UNKNOWN matches any method");

    router_t r;
    router_init(&r);
    ROUTE_ANY(&r, "/api/echo", dummy_handler, NULL);

    route_handler_t h;
    path_params_t p;
    void *ud;

    assert(router_match(&r, METHOD_GET, "/api/echo", &h, &p, &ud) == true);
    assert(router_match(&r, METHOD_POST, "/api/echo", &h, &p, &ud) == true);
    assert(router_match(&r, METHOD_DELETE, "/api/echo", &h, &p, &ud) == true);

    PASS();
}

/* ─── Test 15: MIME type detection ──────────────────────────────────────── */

static void test_mime_types(void) {
    TEST("Static: MIME type detection by extension");

    assert(strcmp(mime_type_for("style.css"), "text/css; charset=utf-8") == 0);
    assert(strcmp(mime_type_for("app.js"), "application/javascript; charset=utf-8") == 0);
    assert(strcmp(mime_type_for("page.html"), "text/html; charset=utf-8") == 0);
    assert(strcmp(mime_type_for("photo.png"), "image/png") == 0);
    assert(strcmp(mime_type_for("photo.jpg"), "image/jpeg") == 0);
    assert(strcmp(mime_type_for("data.json"), "application/json; charset=utf-8") == 0);
    assert(strcmp(mime_type_for("font.woff2"), "font/woff2") == 0);
    assert(strcmp(mime_type_for("unknown.xyz"), "application/octet-stream") == 0);

    PASS();
}

/* ─── Test 16: Response header update ───────────────────────────────────── */

static void test_response_header_update(void) {
    TEST("HTTP response: header update (overwrite existing)");

    http_response_t res;
    http_response_init(&res);
    http_response_set_header(&res, "X-Test", "first");
    http_response_set_header(&res, "X-Test", "second");

    size_t len;
    uint8_t *buf = http_response_serialize(&res, &len);
    assert(buf != NULL);

    /* Should contain "second" not "first" */
    assert(strstr((char *)buf, "X-Test: second\r\n") != NULL);
    assert(strstr((char *)buf, "X-Test: first\r\n") == NULL);

    free(buf);
    http_response_free(&res);
    PASS();
}

/* ─── Test 17: Parse URL-encoded path ───────────────────────────────────── */

static void test_parse_encoded_path(void) {
    TEST("HTTP parse: URL-encoded path decoding");

    const char *raw =
        "GET /files/my%20document.txt HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    http_request_t req;
    assert(http_parse_request((const uint8_t *)raw, strlen(raw), &req) == HTTP_OK);
    assert(strcmp(req.path, "/files/my document.txt") == 0);

    http_request_free(&req);
    PASS();
}

/* ─── Test 18: Router user_data passthrough ─────────────────────────────── */

static void test_router_userdata(void) {
    TEST("Router: user_data passthrough");

    int my_data = 42;
    router_t r;
    router_init(&r);
    ROUTE_GET(&r, "/test", dummy_handler, &my_data);

    route_handler_t h;
    path_params_t p;
    void *ud;

    assert(router_match(&r, METHOD_GET, "/test", &h, &p, &ud) == true);
    assert(ud == &my_data);
    assert(*(int *)ud == 42);

    PASS();
}

/* ─── Main ──────────────────────────────────────────────────────────────── */

int main(void) {
    printf("\n=== ForgeHTTP Test Suite ===\n\n");

    test_url_decode();
    test_methods();
    test_status_reasons();
    test_parse_get();
    test_parse_query();
    test_parse_post();
    test_parse_http10();
    test_headers_end();
    test_response_build();
    test_error_response();
    test_router_exact();
    test_router_params();
    test_router_wildcard();
    test_router_any_method();
    test_mime_types();
    test_response_header_update();
    test_parse_encoded_path();
    test_router_userdata();

    printf("\n=== Results: %d/%d passed ===\n\n", tests_passed, tests_run);
    return (tests_passed == tests_run) ? 0 : 1;
}
