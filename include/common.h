/*
 * common.h — shared types, constants, and utilities for ForgeHTTP
 */

#ifndef FORGEHTTP_COMMON_H
#define FORGEHTTP_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>

/* ─── Constants ─────────────────────────────────────────────────────────── */

#define SERVER_NAME        "ForgeHTTP/1.0"
#define MAX_HEADERS        32
#define MAX_HEADER_NAME    128
#define MAX_HEADER_VALUE   512
#define MAX_URI_LEN        8192
#define MAX_METHOD_LEN     16
#define MAX_PATH_LEN       4096
#define MAX_QUERY_LEN      4096
#define MAX_REQUEST_SIZE   (16 * 1024)   /* 16 KB max request headers */
#define MAX_BODY_SIZE      (1024 * 1024) /* 1 MB max body     */
#define READ_BUF_SIZE      8192
#define SEND_BUF_SIZE      (64 * 1024)

#define DEFAULT_PORT       8080
#define DEFAULT_BACKLOG    128
#define DEFAULT_THREADS    8
#define DEFAULT_TIMEOUT    30  /* seconds */

/* ─── Return codes ──────────────────────────────────────────────────────── */

typedef enum {
    HTTP_OK          =  0,
    HTTP_ERR_IO      = -1,
    HTTP_ERR_PARSE   = -2,
    HTTP_ERR_OOM     = -3,
    HTTP_ERR_FULL    = -4,
    HTTP_ERR_TIMEOUT = -5,
    HTTP_ERR_INVALID = -6,
    HTTP_ERR_CLOSED  = -7,
} http_result_t;

/* ─── Logging ───────────────────────────────────────────────────────────── */

typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO  = 1,
    LOG_WARN  = 2,
    LOG_ERROR = 3,
} log_level_t;

extern log_level_t g_log_level;

#define LOG(level, fmt, ...) \
    do { \
        if ((level) >= g_log_level) { \
            const char *lvl_str[] = {"DEBUG", "INFO", "WARN", "ERROR"}; \
            time_t now = time(NULL); \
            struct tm *tm = localtime(&now); \
            char timebuf[32]; \
            strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", tm); \
            fprintf(stderr, "[%s] [%s] " fmt "\n", \
                    timebuf, lvl_str[level], ##__VA_ARGS__); \
        } \
    } while (0)

/* ─── Utility ───────────────────────────────────────────────────────────── */

/* Safe string copy that always NUL-terminates */
static inline void safe_strcpy(char *dst, const char *src, size_t dst_size) {
    if (dst_size == 0) return;
    strncpy(dst, src, dst_size - 1);
    dst[dst_size - 1] = '\0';
}

#endif /* FORGEHTTP_COMMON_H */
