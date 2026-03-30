/*
 * worker.h — thread pool and connection handling declarations
 *
 * The worker pool manages a fixed number of threads that pull client
 * connections from a shared queue.  Each worker:
 *   1. Reads the full HTTP request from the socket
 *   2. Parses it into an http_request_t
 *   3. Routes it to a handler via the router
 *   4. Serializes and sends the response
 *   5. Handles keep-alive or closes the connection
 *
 * The queue is a bounded, thread-safe ring buffer protected by a mutex
 * and condition variable.
 */

#ifndef FORGEHTTP_WORKER_H
#define FORGEHTTP_WORKER_H

#include <pthread.h>
#include "common.h"
#include "router.h"

#define QUEUE_CAPACITY  1024

/* ─── Connection ────────────────────────────────────────────────────────── */

typedef struct {
    int   fd;
    char  client_ip[64];
    int   client_port;
} connection_t;

/* ─── Thread-safe connection queue ──────────────────────────────────────── */

typedef struct {
    connection_t    items[QUEUE_CAPACITY];
    int             head;
    int             tail;
    int             count;
    pthread_mutex_t mutex;
    pthread_cond_t  not_empty;
    pthread_cond_t  not_full;
    bool            shutdown;
} conn_queue_t;

void conn_queue_init(conn_queue_t *q);
void conn_queue_destroy(conn_queue_t *q);
void conn_queue_push(conn_queue_t *q, const connection_t *conn);
bool conn_queue_pop(conn_queue_t *q, connection_t *out);  /* false on shutdown */
void conn_queue_shutdown(conn_queue_t *q);

/* ─── Worker pool ───────────────────────────────────────────────────────── */

typedef struct {
    pthread_t    *threads;
    int           num_threads;
    conn_queue_t  queue;
    router_t     *router;
    const char   *static_root;     /* root directory for static files */
    int           timeout_sec;
} worker_pool_t;

http_result_t worker_pool_start(worker_pool_t *pool, int num_threads,
                                 router_t *router, const char *static_root,
                                 int timeout_sec);
void          worker_pool_submit(worker_pool_t *pool, const connection_t *conn);
void          worker_pool_stop(worker_pool_t *pool);

/* ─── Stats (atomic) ────────────────────────────────────────────────────── */

typedef struct {
    _Atomic uint64_t total_requests;
    _Atomic uint64_t active_connections;
    _Atomic uint64_t bytes_sent;
    _Atomic uint64_t bytes_received;
    _Atomic uint64_t errors;
    time_t           start_time;
} server_stats_t;

extern server_stats_t g_stats;

#endif /* FORGEHTTP_WORKER_H */
