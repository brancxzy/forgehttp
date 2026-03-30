/*
 * worker.c — thread pool and connection handling
 *
 * Workers pull connections from a shared queue, read + parse the HTTP
 * request, route to a handler, serialize and send the response.
 * Supports HTTP/1.1 keep-alive.
 */

#include <unistd.h>
#include <stdatomic.h>
#include "worker.h"
#include "net.h"
#include "static.h"

/* ─── Global stats ──────────────────────────────────────────────────────── */

server_stats_t g_stats;
log_level_t    g_log_level = LOG_INFO;

/* ─── Connection queue ──────────────────────────────────────────────────── */

void conn_queue_init(conn_queue_t *q) {
    q->head     = 0;
    q->tail     = 0;
    q->count    = 0;
    q->shutdown = false;
    pthread_mutex_init(&q->mutex, NULL);
    pthread_cond_init(&q->not_empty, NULL);
    pthread_cond_init(&q->not_full, NULL);
}

void conn_queue_destroy(conn_queue_t *q) {
    pthread_mutex_destroy(&q->mutex);
    pthread_cond_destroy(&q->not_empty);
    pthread_cond_destroy(&q->not_full);
}

void conn_queue_push(conn_queue_t *q, const connection_t *conn) {
    pthread_mutex_lock(&q->mutex);
    while (q->count >= QUEUE_CAPACITY && !q->shutdown)
        pthread_cond_wait(&q->not_full, &q->mutex);

    if (q->shutdown) {
        pthread_mutex_unlock(&q->mutex);
        return;
    }

    q->items[q->tail] = *conn;
    q->tail = (q->tail + 1) % QUEUE_CAPACITY;
    q->count++;
    pthread_cond_signal(&q->not_empty);
    pthread_mutex_unlock(&q->mutex);
}

bool conn_queue_pop(conn_queue_t *q, connection_t *out) {
    pthread_mutex_lock(&q->mutex);
    while (q->count == 0 && !q->shutdown)
        pthread_cond_wait(&q->not_empty, &q->mutex);

    if (q->shutdown && q->count == 0) {
        pthread_mutex_unlock(&q->mutex);
        return false;
    }

    *out = q->items[q->head];
    q->head = (q->head + 1) % QUEUE_CAPACITY;
    q->count--;
    pthread_cond_signal(&q->not_full);
    pthread_mutex_unlock(&q->mutex);
    return true;
}

void conn_queue_shutdown(conn_queue_t *q) {
    pthread_mutex_lock(&q->mutex);
    q->shutdown = true;
    pthread_cond_broadcast(&q->not_empty);
    pthread_cond_broadcast(&q->not_full);
    pthread_mutex_unlock(&q->mutex);
}

/* ─── Handle one HTTP request on a connection ───────────────────────────── */

static bool handle_request(int fd, router_t *router, const char *static_root,
                           const char *client_ip, int client_port,
                           int timeout_sec) {
    uint8_t buf[MAX_REQUEST_SIZE];
    size_t  total = 0;
    size_t  headers_end = 0;

    /* Read until we have complete headers */
    while (total < MAX_REQUEST_SIZE) {
        ssize_t n = net_read(fd, buf + total, sizeof(buf) - total, timeout_sec);
        if (n <= 0) return false;  /* timeout, EOF, or error */

        total += (size_t)n;
        atomic_fetch_add(&g_stats.bytes_received, (uint64_t)n);

        headers_end = http_find_headers_end(buf, total);
        if (headers_end > 0) break;
    }

    if (headers_end == 0) return false;

    /* Quick peek at Content-Length to read body if needed */
    /* Parse headers first */
    http_request_t req;
    http_result_t rc = http_parse_request(buf, total, &req);
    if (rc != HTTP_OK) {
        http_response_t res;
        http_response_init(&res);
        http_response_error(&res, STATUS_400);
        size_t res_len;
        uint8_t *res_buf = http_response_serialize(&res, &res_len);
        if (res_buf) {
            net_write_all(fd, res_buf, res_len);
            free(res_buf);
        }
        http_response_free(&res);
        return false;
    }

    /* Read remaining body if Content-Length says there's more */
    if (req.content_length > 0 && req.body_len < req.content_length) {
        size_t need = req.content_length - req.body_len;
        if (need > MAX_BODY_SIZE) {
            http_response_t res;
            http_response_init(&res);
            http_response_error(&res, STATUS_413);
            size_t res_len;
            uint8_t *res_buf = http_response_serialize(&res, &res_len);
            if (res_buf) {
                net_write_all(fd, res_buf, res_len);
                free(res_buf);
            }
            http_response_free(&res);
            http_request_free(&req);
            return false;
        }
        /* Read remaining body bytes */
        uint8_t *new_body = realloc(req.body, req.content_length + 1);
        if (new_body) {
            req.body = new_body;
            while (req.body_len < req.content_length) {
                ssize_t n = net_read(fd, req.body + req.body_len,
                                     req.content_length - req.body_len, timeout_sec);
                if (n <= 0) { http_request_free(&req); return false; }
                req.body_len += (size_t)n;
                atomic_fetch_add(&g_stats.bytes_received, (uint64_t)n);
            }
            req.body[req.body_len] = '\0';
        }
    }

    safe_strcpy(req.client_ip, client_ip, sizeof(req.client_ip));
    req.client_port = client_port;

    /* Route the request */
    http_response_t res;
    http_response_init(&res);

    route_handler_t handler;
    path_params_t   params;
    void           *user_data;

    if (router_match(router, req.method, req.path, &handler, &params, &user_data)) {
        handler(&req, &params, &res, user_data);
    } else if (static_root && static_root[0]) {
        /* Fall through to static file server */
        static_file_serve(static_root, req.path, &req, &res);
    } else {
        http_response_error(&res, STATUS_404);
    }

    /* Set connection header */
    if (req.keep_alive) {
        http_response_set_header(&res, "Connection", "keep-alive");
    } else {
        http_response_set_header(&res, "Connection", "close");
    }

    /* Serialize and send */
    size_t res_len;
    uint8_t *res_buf = http_response_serialize(&res, &res_len);

    bool sent_ok = false;
    if (res_buf) {
        sent_ok = (net_write_all(fd, res_buf, res_len) == 0);
        atomic_fetch_add(&g_stats.bytes_sent, (uint64_t)res_len);
        free(res_buf);
    }

    LOG(LOG_INFO, "%s:%d %s %s → %d (%zu bytes)",
        client_ip, client_port,
        method_to_str(req.method), req.path,
        (int)res.status, res_len);

    atomic_fetch_add(&g_stats.total_requests, 1);

    bool keep = req.keep_alive && sent_ok;

    http_request_free(&req);
    http_response_free(&res);

    return keep;
}

/* ─── Worker thread entry ───────────────────────────────────────────────── */

static void *worker_thread(void *arg) {
    worker_pool_t *pool = (worker_pool_t *)arg;
    connection_t conn;

    while (conn_queue_pop(&pool->queue, &conn)) {
        atomic_fetch_add(&g_stats.active_connections, 1);

        net_set_timeout(conn.fd, pool->timeout_sec);

        /* Handle requests (keep-alive loop) */
        while (handle_request(conn.fd, pool->router, pool->static_root,
                              conn.client_ip, conn.client_port,
                              pool->timeout_sec)) {
            /* keep processing requests on this connection */
        }

        close(conn.fd);
        atomic_fetch_sub(&g_stats.active_connections, 1);
    }

    return NULL;
}

/* ─── Worker pool management ────────────────────────────────────────────── */

http_result_t worker_pool_start(worker_pool_t *pool, int num_threads,
                                 router_t *router, const char *static_root,
                                 int timeout_sec) {
    pool->num_threads = num_threads;
    pool->router      = router;
    pool->static_root = static_root;
    pool->timeout_sec = timeout_sec;

    conn_queue_init(&pool->queue);

    pool->threads = calloc(num_threads, sizeof(pthread_t));
    if (!pool->threads) return HTTP_ERR_OOM;

    for (int i = 0; i < num_threads; i++) {
        if (pthread_create(&pool->threads[i], NULL, worker_thread, pool) != 0) {
            LOG(LOG_ERROR, "Failed to create worker thread %d", i);
            return HTTP_ERR_IO;
        }
    }

    LOG(LOG_INFO, "Started %d worker threads", num_threads);
    return HTTP_OK;
}

void worker_pool_submit(worker_pool_t *pool, const connection_t *conn) {
    conn_queue_push(&pool->queue, conn);
}

void worker_pool_stop(worker_pool_t *pool) {
    conn_queue_shutdown(&pool->queue);

    for (int i = 0; i < pool->num_threads; i++) {
        pthread_join(pool->threads[i], NULL);
    }

    free(pool->threads);
    conn_queue_destroy(&pool->queue);
    LOG(LOG_INFO, "Worker pool stopped");
}
