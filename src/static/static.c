/*
 * static.c — static file server
 *
 * Serves files from a root directory with MIME type detection,
 * directory index fallback, path traversal prevention, and
 * Last-Modified / If-Modified-Since caching.
 */

#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include "static.h"

/* ─── MIME type table ───────────────────────────────────────────────────── */

static const struct { const char *ext; const char *mime; } mime_table[] = {
    /* Web */
    {".html",  "text/html; charset=utf-8"},
    {".htm",   "text/html; charset=utf-8"},
    {".css",   "text/css; charset=utf-8"},
    {".js",    "application/javascript; charset=utf-8"},
    {".json",  "application/json; charset=utf-8"},
    {".xml",   "application/xml; charset=utf-8"},
    {".txt",   "text/plain; charset=utf-8"},
    {".csv",   "text/csv; charset=utf-8"},

    /* Images */
    {".png",   "image/png"},
    {".jpg",   "image/jpeg"},
    {".jpeg",  "image/jpeg"},
    {".gif",   "image/gif"},
    {".svg",   "image/svg+xml"},
    {".ico",   "image/x-icon"},
    {".webp",  "image/webp"},
    {".avif",  "image/avif"},

    /* Fonts */
    {".woff",  "font/woff"},
    {".woff2", "font/woff2"},
    {".ttf",   "font/ttf"},
    {".otf",   "font/otf"},
    {".eot",   "application/vnd.ms-fontobject"},

    /* Media */
    {".mp3",   "audio/mpeg"},
    {".mp4",   "video/mp4"},
    {".webm",  "video/webm"},
    {".ogg",   "audio/ogg"},
    {".wav",   "audio/wav"},

    /* Archives */
    {".zip",   "application/zip"},
    {".gz",    "application/gzip"},
    {".tar",   "application/x-tar"},

    /* Misc */
    {".pdf",   "application/pdf"},
    {".wasm",  "application/wasm"},
    {".map",   "application/json"},
};

const char *mime_type_for(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";

    for (size_t i = 0; i < sizeof(mime_table)/sizeof(mime_table[0]); i++) {
        if (strcasecmp(dot, mime_table[i].ext) == 0)
            return mime_table[i].mime;
    }
    return "application/octet-stream";
}

/* ─── Path safety check ─────────────────────────────────────────────────── */

/*
 * Check if a path is safe (no directory traversal).
 * Returns false if the path contains ".." segments that would escape root.
 */
static bool path_is_safe(const char *path) {
    /* Reject any path containing ".." */
    const char *p = path;
    while (*p) {
        if (p[0] == '.' && p[1] == '.') {
            if (p == path || p[-1] == '/') {
                if (p[2] == '\0' || p[2] == '/')
                    return false;
            }
        }
        p++;
    }
    /* Reject absolute paths */
    if (path[0] == '/' && path[1] == '/') return false;
    return true;
}

/* ─── Format HTTP date ──────────────────────────────────────────────────── */

static void format_http_date(time_t t, char *buf, size_t buf_size) {
    struct tm *gm = gmtime(&t);
    strftime(buf, buf_size, "%a, %d %b %Y %H:%M:%S GMT", gm);
}

/* ─── Parse If-Modified-Since ───────────────────────────────────────────── */

static time_t parse_http_date(const char *str) {
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    /* Try RFC 7231 format: "Sun, 06 Nov 1994 08:49:37 GMT" */
    if (strptime(str, "%a, %d %b %Y %H:%M:%S GMT", &tm))
        return timegm(&tm);
    return 0;
}

/* ─── Serve a static file ───────────────────────────────────────────────── */

void static_file_serve(const char *root, const char *path,
                       const http_request_t *req, http_response_t *res) {
    /* Safety check */
    if (!path_is_safe(path)) {
        http_response_error(res, STATUS_403);
        return;
    }

    /* Build full file path */
    char filepath[MAX_PATH_LEN * 2];
    if (strcmp(path, "/") == 0) {
        snprintf(filepath, sizeof(filepath), "%s/index.html", root);
    } else {
        snprintf(filepath, sizeof(filepath), "%s%s", root, path);
    }

    /* Stat the file */
    struct stat st;
    if (stat(filepath, &st) < 0) {
        /* Try appending index.html for directories */
        if (path[strlen(path) - 1] == '/') {
            char idx[MAX_PATH_LEN * 2];
            snprintf(idx, sizeof(idx), "%sindex.html", filepath);
            if (stat(idx, &st) == 0 && S_ISREG(st.st_mode)) {
                safe_strcpy(filepath, idx, sizeof(filepath));
                goto serve_file;
            }
        }
        http_response_error(res, STATUS_404);
        return;
    }

    /* If it's a directory, try index.html inside it */
    if (S_ISDIR(st.st_mode)) {
        char idx[MAX_PATH_LEN * 2];
        snprintf(idx, sizeof(idx), "%s/index.html", filepath);
        if (stat(idx, &st) == 0 && S_ISREG(st.st_mode)) {
            safe_strcpy(filepath, idx, sizeof(filepath));
        } else {
            http_response_error(res, STATUS_403);
            return;
        }
    }

serve_file:;
    /* Check If-Modified-Since */
    const char *ims = http_request_header(req, "If-Modified-Since");
    if (ims) {
        time_t ims_time = parse_http_date(ims);
        if (ims_time > 0 && st.st_mtime <= ims_time) {
            http_response_set_status(res, STATUS_304);
            return;
        }
    }

    /* Open and read the file */
    int fd = open(filepath, O_RDONLY);
    if (fd < 0) {
        http_response_error(res, STATUS_403);
        return;
    }

    size_t file_size = (size_t)st.st_size;
    uint8_t *file_data = malloc(file_size);
    if (!file_data) {
        close(fd);
        http_response_error(res, STATUS_500);
        return;
    }

    size_t total_read = 0;
    while (total_read < file_size) {
        ssize_t n = read(fd, file_data + total_read, file_size - total_read);
        if (n <= 0) break;
        total_read += (size_t)n;
    }
    close(fd);

    if (total_read != file_size) {
        free(file_data);
        http_response_error(res, STATUS_500);
        return;
    }

    /* Set response */
    const char *mime = mime_type_for(filepath);
    http_response_set_status(res, STATUS_200);
    http_response_set_body(res, file_data, file_size, mime);

    /* Last-Modified header */
    char date_buf[128];
    format_http_date(st.st_mtime, date_buf, sizeof(date_buf));
    http_response_set_header(res, "Last-Modified", date_buf);

    /* Cache-Control for static assets */
    const char *ext = strrchr(filepath, '.');
    if (ext && (strcasecmp(ext, ".css") == 0 ||
                strcasecmp(ext, ".js") == 0 ||
                strcasecmp(ext, ".png") == 0 ||
                strcasecmp(ext, ".jpg") == 0 ||
                strcasecmp(ext, ".jpeg") == 0 ||
                strcasecmp(ext, ".gif") == 0 ||
                strcasecmp(ext, ".woff2") == 0 ||
                strcasecmp(ext, ".ico") == 0)) {
        http_response_set_header(res, "Cache-Control", "public, max-age=86400");
    }

    free(file_data);
}
