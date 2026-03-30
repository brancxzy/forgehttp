/*
 * http.c — HTTP request parser and response builder
 */

#include <ctype.h>
#include "http.h"

/* ─── Method / status helpers ───────────────────────────────────────────── */

static const struct { const char *name; http_method_t method; } method_map[] = {
    {"GET",     METHOD_GET},
    {"POST",    METHOD_POST},
    {"PUT",     METHOD_PUT},
    {"DELETE",  METHOD_DELETE},
    {"HEAD",    METHOD_HEAD},
    {"OPTIONS", METHOD_OPTIONS},
    {"PATCH",   METHOD_PATCH},
};

const char *method_to_str(http_method_t m) {
    for (size_t i = 0; i < sizeof(method_map)/sizeof(method_map[0]); i++)
        if (method_map[i].method == m) return method_map[i].name;
    return "UNKNOWN";
}

http_method_t str_to_method(const char *s, int len) {
    for (size_t i = 0; i < sizeof(method_map)/sizeof(method_map[0]); i++) {
        if ((int)strlen(method_map[i].name) == len &&
            strncmp(s, method_map[i].name, len) == 0)
            return method_map[i].method;
    }
    return METHOD_UNKNOWN;
}

const char *status_reason(http_status_t s) {
    switch (s) {
        case STATUS_200: return "OK";
        case STATUS_201: return "Created";
        case STATUS_204: return "No Content";
        case STATUS_301: return "Moved Permanently";
        case STATUS_302: return "Found";
        case STATUS_304: return "Not Modified";
        case STATUS_400: return "Bad Request";
        case STATUS_403: return "Forbidden";
        case STATUS_404: return "Not Found";
        case STATUS_405: return "Method Not Allowed";
        case STATUS_408: return "Request Timeout";
        case STATUS_413: return "Payload Too Large";
        case STATUS_414: return "URI Too Long";
        case STATUS_500: return "Internal Server Error";
        case STATUS_501: return "Not Implemented";
        case STATUS_503: return "Service Unavailable";
        default:         return "Unknown";
    }
}

/* ─── URL decode ────────────────────────────────────────────────────────── */

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int url_decode(char *dst, const char *src, size_t dst_size) {
    size_t di = 0;
    for (size_t si = 0; src[si] && di < dst_size - 1; si++) {
        if (src[si] == '%' && src[si+1] && src[si+2]) {
            int h = hex_val(src[si+1]);
            int l = hex_val(src[si+2]);
            if (h >= 0 && l >= 0) {
                dst[di++] = (char)((h << 4) | l);
                si += 2;
                continue;
            }
        }
        if (src[si] == '+') {
            dst[di++] = ' ';
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
    return (int)di;
}

/* ─── Request ───────────────────────────────────────────────────────────── */

void http_request_init(http_request_t *req) {
    memset(req, 0, sizeof(http_request_t));
    req->method = METHOD_UNKNOWN;
    req->keep_alive = true;  /* HTTP/1.1 default */
}

void http_request_free(http_request_t *req) {
    if (req->body) {
        free(req->body);
        req->body = NULL;
    }
}

const char *http_request_header(const http_request_t *req, const char *name) {
    for (int i = 0; i < req->num_headers; i++) {
        if (strcasecmp(req->headers[i].name, name) == 0)
            return req->headers[i].value;
    }
    return NULL;
}

/* ─── Response ──────────────────────────────────────────────────────────── */

void http_response_init(http_response_t *res) {
    memset(res, 0, sizeof(http_response_t));
    res->status = STATUS_200;
}

void http_response_free(http_response_t *res) {
    if (res->body_owned && res->body) {
        free(res->body);
        res->body = NULL;
    }
}

void http_response_set_status(http_response_t *res, http_status_t status) {
    res->status = status;
}

void http_response_set_header(http_response_t *res, const char *name, const char *value) {
    /* Update existing header if present */
    for (int i = 0; i < res->num_headers; i++) {
        if (strcasecmp(res->headers[i].name, name) == 0) {
            safe_strcpy(res->headers[i].value, value, MAX_HEADER_VALUE);
            return;
        }
    }
    if (res->num_headers >= MAX_HEADERS) return;
    safe_strcpy(res->headers[res->num_headers].name, name, MAX_HEADER_NAME);
    safe_strcpy(res->headers[res->num_headers].value, value, MAX_HEADER_VALUE);
    res->num_headers++;
}

void http_response_set_body(http_response_t *res, const uint8_t *data, size_t len,
                            const char *content_type) {
    if (res->body_owned && res->body) free(res->body);

    res->body = malloc(len);
    if (!res->body) { res->body_len = 0; return; }
    memcpy(res->body, data, len);
    res->body_len  = len;
    res->body_owned = true;

    if (content_type) {
        http_response_set_header(res, "Content-Type", content_type);
    }
    char cl[32];
    snprintf(cl, sizeof(cl), "%zu", len);
    http_response_set_header(res, "Content-Length", cl);
}

void http_response_set_body_str(http_response_t *res, const char *str,
                                const char *content_type) {
    http_response_set_body(res, (const uint8_t *)str, strlen(str), content_type);
}

uint8_t *http_response_serialize(const http_response_t *res, size_t *out_len) {
    /* Calculate size: status line + headers + blank line + body */
    size_t est = 256;  /* status line */
    for (int i = 0; i < res->num_headers; i++)
        est += strlen(res->headers[i].name) + strlen(res->headers[i].value) + 4;
    est += 2;  /* final CRLF */
    est += res->body_len;

    uint8_t *buf = malloc(est + 512);  /* extra room */
    if (!buf) { *out_len = 0; return NULL; }

    int off = sprintf((char *)buf, "HTTP/1.1 %d %s\r\n",
                      (int)res->status, status_reason(res->status));

    /* Server header */
    off += sprintf((char *)buf + off, "Server: %s\r\n", SERVER_NAME);

    /* Date header */
    time_t now = time(NULL);
    struct tm *gm = gmtime(&now);
    char datebuf[128];
    strftime(datebuf, sizeof(datebuf), "%a, %d %b %Y %H:%M:%S GMT", gm);
    off += sprintf((char *)buf + off, "Date: %s\r\n", datebuf);

    /* Custom headers */
    for (int i = 0; i < res->num_headers; i++) {
        off += sprintf((char *)buf + off, "%s: %s\r\n",
                       res->headers[i].name, res->headers[i].value);
    }

    /* End of headers */
    off += sprintf((char *)buf + off, "\r\n");

    /* Body */
    if (res->body && res->body_len > 0) {
        memcpy(buf + off, res->body, res->body_len);
        off += (int)res->body_len;
    }

    *out_len = (size_t)off;
    return buf;
}

/* ─── Error response helper ─────────────────────────────────────────────── */

void http_response_error(http_response_t *res, http_status_t status) {
    http_response_set_status(res, status);
    char body[512];
    snprintf(body, sizeof(body),
             "<html><head><title>%d %s</title></head>"
             "<body><h1>%d %s</h1></body></html>\n",
             (int)status, status_reason(status),
             (int)status, status_reason(status));
    http_response_set_body_str(res, body, "text/html; charset=utf-8");
    http_response_set_header(res, "Connection", "close");
}

/* ─── Find end of headers ───────────────────────────────────────────────── */

size_t http_find_headers_end(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i+1] == '\n' &&
            buf[i+2] == '\r' && buf[i+3] == '\n')
            return i + 4;
    }
    return 0;
}

/* ─── Parse request ─────────────────────────────────────────────────────── */

http_result_t http_parse_request(const uint8_t *buf, size_t buf_len,
                                  http_request_t *req) {
    http_request_init(req);

    const char *data = (const char *)buf;
    const char *end  = data + buf_len;

    /* ── Request line: METHOD SP URI SP VERSION CRLF ─────────────────── */

    /* Method */
    const char *sp1 = memchr(data, ' ', end - data);
    if (!sp1) return HTTP_ERR_PARSE;

    req->method = str_to_method(data, (int)(sp1 - data));
    if (req->method == METHOD_UNKNOWN) return HTTP_ERR_PARSE;

    /* URI */
    const char *uri_start = sp1 + 1;
    const char *sp2 = memchr(uri_start, ' ', end - uri_start);
    if (!sp2) return HTTP_ERR_PARSE;

    int uri_len = (int)(sp2 - uri_start);
    if (uri_len >= MAX_URI_LEN) return HTTP_ERR_PARSE;
    memcpy(req->uri, uri_start, uri_len);
    req->uri[uri_len] = '\0';

    /* Split URI into path and query */
    char *qmark = strchr(req->uri, '?');
    if (qmark) {
        int path_len = (int)(qmark - req->uri);
        memcpy(req->path, req->uri, path_len);
        req->path[path_len] = '\0';
        safe_strcpy(req->query, qmark + 1, MAX_QUERY_LEN);
    } else {
        safe_strcpy(req->path, req->uri, MAX_PATH_LEN);
        req->query[0] = '\0';
    }

    /* URL-decode path */
    char decoded[MAX_PATH_LEN];
    url_decode(decoded, req->path, sizeof(decoded));
    safe_strcpy(req->path, decoded, MAX_PATH_LEN);

    /* Version */
    const char *ver_start = sp2 + 1;
    const char *crlf = strstr(ver_start, "\r\n");
    if (!crlf) return HTTP_ERR_PARSE;

    int ver_len = (int)(crlf - ver_start);
    if (ver_len >= 16) return HTTP_ERR_PARSE;
    memcpy(req->version, ver_start, ver_len);
    req->version[ver_len] = '\0';

    /* Default keep-alive based on HTTP version */
    req->keep_alive = (strstr(req->version, "1.1") != NULL);

    /* ── Headers ─────────────────────────────────────────────────────── */

    const char *hdr = crlf + 2;
    while (hdr < end - 1 && !(hdr[0] == '\r' && hdr[1] == '\n')) {
        if (req->num_headers >= MAX_HEADERS) break;

        /* Find the colon */
        const char *colon = memchr(hdr, ':', end - hdr);
        if (!colon) break;

        /* Header name */
        int name_len = (int)(colon - hdr);
        if (name_len >= MAX_HEADER_NAME) name_len = MAX_HEADER_NAME - 1;
        memcpy(req->headers[req->num_headers].name, hdr, name_len);
        req->headers[req->num_headers].name[name_len] = '\0';

        /* Header value (skip leading spaces) */
        const char *val = colon + 1;
        while (val < end && *val == ' ') val++;
        const char *val_end = strstr(val, "\r\n");
        if (!val_end) break;

        int val_len = (int)(val_end - val);
        if (val_len >= MAX_HEADER_VALUE) val_len = MAX_HEADER_VALUE - 1;
        memcpy(req->headers[req->num_headers].value, val, val_len);
        req->headers[req->num_headers].value[val_len] = '\0';

        req->num_headers++;
        hdr = val_end + 2;
    }

    /* ── Parse specific headers ──────────────────────────────────────── */

    const char *cl = http_request_header(req, "Content-Length");
    req->content_length = cl ? (size_t)atol(cl) : 0;

    const char *conn = http_request_header(req, "Connection");
    if (conn) {
        if (strcasecmp(conn, "close") == 0)      req->keep_alive = false;
        if (strcasecmp(conn, "keep-alive") == 0)  req->keep_alive = true;
    }

    /* ── Body ────────────────────────────────────────────────────────── */

    size_t headers_end = http_find_headers_end(buf, buf_len);
    if (headers_end > 0 && req->content_length > 0) {
        size_t body_avail = buf_len - headers_end;
        size_t to_copy = (body_avail < req->content_length) ? body_avail : req->content_length;
        req->body = malloc(to_copy + 1);
        if (req->body) {
            memcpy(req->body, buf + headers_end, to_copy);
            req->body[to_copy] = '\0';
            req->body_len = to_copy;
        }
    }

    return HTTP_OK;
}
