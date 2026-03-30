/*
 * http.h — HTTP request/response types and parser declarations
 *
 * Parses raw bytes from a TCP socket into structured HTTP requests.
 * Builds HTTP responses with proper headers, status lines, and bodies.
 *
 * Supports HTTP/1.1 with:
 *   - All standard methods (GET, POST, PUT, DELETE, HEAD, OPTIONS, PATCH)
 *   - Header parsing with case-insensitive name matching
 *   - Query string parsing
 *   - Content-Length body reading
 *   - Connection: keep-alive / close
 */

#ifndef FORGEHTTP_HTTP_H
#define FORGEHTTP_HTTP_H

#include "common.h"

/* ─── HTTP Methods ──────────────────────────────────────────────────────── */

typedef enum {
    METHOD_GET,
    METHOD_POST,
    METHOD_PUT,
    METHOD_DELETE,
    METHOD_HEAD,
    METHOD_OPTIONS,
    METHOD_PATCH,
    METHOD_UNKNOWN,
} http_method_t;

const char *method_to_str(http_method_t m);
http_method_t str_to_method(const char *s, int len);

/* ─── HTTP Status Codes ─────────────────────────────────────────────────── */

typedef enum {
    STATUS_200 = 200,
    STATUS_201 = 201,
    STATUS_204 = 204,
    STATUS_301 = 301,
    STATUS_302 = 302,
    STATUS_304 = 304,
    STATUS_400 = 400,
    STATUS_403 = 403,
    STATUS_404 = 404,
    STATUS_405 = 405,
    STATUS_408 = 408,
    STATUS_413 = 413,
    STATUS_414 = 414,
    STATUS_500 = 500,
    STATUS_501 = 501,
    STATUS_503 = 503,
} http_status_t;

const char *status_reason(http_status_t s);

/* ─── HTTP Header ───────────────────────────────────────────────────────── */

typedef struct {
    char name[MAX_HEADER_NAME];
    char value[MAX_HEADER_VALUE];
} http_header_t;

/* ─── HTTP Request ──────────────────────────────────────────────────────── */

typedef struct {
    http_method_t  method;
    char           uri[MAX_URI_LEN];        /* raw URI with query string   */
    char           path[MAX_PATH_LEN];      /* decoded path (no query)     */
    char           query[MAX_QUERY_LEN];    /* raw query string            */
    char           version[16];             /* "HTTP/1.1"                  */

    http_header_t  headers[MAX_HEADERS];
    int            num_headers;

    uint8_t       *body;                    /* heap-allocated, may be NULL */
    size_t         body_len;
    size_t         content_length;

    bool           keep_alive;
    char           client_ip[64];
    int            client_port;
} http_request_t;

void http_request_init(http_request_t *req);
void http_request_free(http_request_t *req);

/* Find a header value by name (case-insensitive). Returns NULL if not found. */
const char *http_request_header(const http_request_t *req, const char *name);

/* ─── HTTP Response ─────────────────────────────────────────────────────── */

typedef struct {
    http_status_t  status;
    http_header_t  headers[MAX_HEADERS];
    int            num_headers;

    uint8_t       *body;                    /* heap-allocated */
    size_t         body_len;
    bool           body_owned;              /* if true, free body on cleanup */
} http_response_t;

void http_response_init(http_response_t *res);
void http_response_free(http_response_t *res);
void http_response_set_status(http_response_t *res, http_status_t status);
void http_response_set_header(http_response_t *res, const char *name, const char *value);
void http_response_set_body(http_response_t *res, const uint8_t *data, size_t len,
                            const char *content_type);
void http_response_set_body_str(http_response_t *res, const char *str,
                                const char *content_type);

/* Serialize response to a buffer for sending. Returns heap-allocated buffer.
 * Caller must free. *out_len is set to the total serialized length. */
uint8_t *http_response_serialize(const http_response_t *res, size_t *out_len);

/* ─── HTTP Parser ───────────────────────────────────────────────────────── */

/*
 * Parse raw bytes into an http_request_t.
 * `buf` must contain the complete request (headers + body).
 * `buf_len` is the number of valid bytes in buf.
 * Returns HTTP_OK on success, error code on failure.
 */
http_result_t http_parse_request(const uint8_t *buf, size_t buf_len,
                                  http_request_t *req);

/* Find the end of headers (\r\n\r\n) in a buffer.
 * Returns the offset just past the double CRLF, or 0 if not found. */
size_t http_find_headers_end(const uint8_t *buf, size_t len);

/* URL-decode a string in-place. Returns decoded length. */
int url_decode(char *dst, const char *src, size_t dst_size);

/* ─── Pre-built error responses ─────────────────────────────────────────── */

void http_response_error(http_response_t *res, http_status_t status);

#endif /* FORGEHTTP_HTTP_H */
