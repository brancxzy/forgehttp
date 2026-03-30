/*
 * main.c — ForgeHTTP entry point
 *
 * Usage: forgehttp [OPTIONS]
 *
 * Options:
 *   -p PORT       Listen port (default: 8080)
 *   -t THREADS    Worker threads (default: 8)
 *   -d DIR        Static file root directory (default: ./www)
 *   -T TIMEOUT    Connection timeout in seconds (default: 30)
 *   -v            Verbose logging (debug level)
 *   -h            Show help
 */

#include <signal.h>
#include <unistd.h>
#include <stdatomic.h>
#include "common.h"
#include "net.h"
#include "http.h"
#include "router.h"
#include "worker.h"
#include "static.h"

static volatile sig_atomic_t g_running = 1;

static void signal_handler(int sig) {
    (void)sig;
    g_running = 0;
}

/* ─── Built-in API handlers ─────────────────────────────────────────────── */

/* GET /api/status — server status and stats */
static void handle_status(const http_request_t *req, const path_params_t *params,
                          http_response_t *res, void *user_data) {
    (void)req; (void)params; (void)user_data;

    time_t uptime = time(NULL) - g_stats.start_time;
    int days  = (int)(uptime / 86400);
    int hours = (int)((uptime % 86400) / 3600);
    int mins  = (int)((uptime % 3600) / 60);
    int secs  = (int)(uptime % 60);

    char body[1024];
    snprintf(body, sizeof(body),
             "{\n"
             "  \"server\": \"%s\",\n"
             "  \"status\": \"running\",\n"
             "  \"uptime\": \"%dd %dh %dm %ds\",\n"
             "  \"total_requests\": %llu,\n"
             "  \"active_connections\": %llu,\n"
             "  \"bytes_sent\": %llu,\n"
             "  \"bytes_received\": %llu,\n"
             "  \"errors\": %llu\n"
             "}\n",
             SERVER_NAME,
             days, hours, mins, secs,
             (unsigned long long)atomic_load(&g_stats.total_requests),
             (unsigned long long)atomic_load(&g_stats.active_connections),
             (unsigned long long)atomic_load(&g_stats.bytes_sent),
             (unsigned long long)atomic_load(&g_stats.bytes_received),
             (unsigned long long)atomic_load(&g_stats.errors));

    http_response_set_status(res, STATUS_200);
    http_response_set_body_str(res, body, "application/json; charset=utf-8");
}

/* GET /api/echo — echo back request info */
static void handle_echo(const http_request_t *req, const path_params_t *params,
                        http_response_t *res, void *user_data) {
    (void)params; (void)user_data;

    char body[4096];
    int off = 0;
    off += snprintf(body + off, sizeof(body) - off,
                    "{\n  \"method\": \"%s\",\n", method_to_str(req->method));
    off += snprintf(body + off, sizeof(body) - off,
                    "  \"path\": \"%s\",\n", req->path);
    off += snprintf(body + off, sizeof(body) - off,
                    "  \"query\": \"%s\",\n", req->query);
    off += snprintf(body + off, sizeof(body) - off,
                    "  \"version\": \"%s\",\n", req->version);
    off += snprintf(body + off, sizeof(body) - off,
                    "  \"client_ip\": \"%s\",\n", req->client_ip);
    off += snprintf(body + off, sizeof(body) - off,
                    "  \"headers\": {\n");
    for (int i = 0; i < req->num_headers; i++) {
        off += snprintf(body + off, sizeof(body) - off,
                        "    \"%s\": \"%s\"%s\n",
                        req->headers[i].name, req->headers[i].value,
                        (i < req->num_headers - 1) ? "," : "");
    }
    off += snprintf(body + off, sizeof(body) - off, "  }");

    if (req->body && req->body_len > 0) {
        off += snprintf(body + off, sizeof(body) - off,
                        ",\n  \"body_length\": %zu", req->body_len);
    }
    off += snprintf(body + off, sizeof(body) - off, "\n}\n");

    http_response_set_status(res, STATUS_200);
    http_response_set_body_str(res, body, "application/json; charset=utf-8");
}

/* GET /api/hello/:name — parameterized route demo */
static void handle_hello(const http_request_t *req, const path_params_t *params,
                         http_response_t *res, void *user_data) {
    (void)req; (void)user_data;

    const char *name = params_get(params, "name");
    if (!name) name = "world";

    char body[256];
    snprintf(body, sizeof(body),
             "{\"message\": \"Hello, %s!\"}\n", name);

    http_response_set_status(res, STATUS_200);
    http_response_set_body_str(res, body, "application/json; charset=utf-8");
}

/* ─── Usage ─────────────────────────────────────────────────────────────── */

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [OPTIONS]\n"
            "\n"
            "Options:\n"
            "  -p PORT       Listen port (default: %d)\n"
            "  -t THREADS    Worker threads (default: %d)\n"
            "  -d DIR        Static file root (default: ./www)\n"
            "  -T TIMEOUT    Connection timeout in seconds (default: %d)\n"
            "  -v            Verbose / debug logging\n"
            "  -h            Show this help\n"
            "\n"
            "Built-in API routes:\n"
            "  GET /api/status       Server stats (JSON)\n"
            "  GET /api/echo         Echo request info (JSON)\n"
            "  GET /api/hello/:name  Greeting with path parameter\n"
            "\n"
            "Static files are served from the root directory.\n"
            "The server looks for index.html in directories.\n",
            prog, DEFAULT_PORT, DEFAULT_THREADS, DEFAULT_TIMEOUT);
}

/* ─── Main ──────────────────────────────────────────────────────────────── */

int main(int argc, char *argv[]) {
    uint16_t port       = DEFAULT_PORT;
    int      threads    = DEFAULT_THREADS;
    int      timeout    = DEFAULT_TIMEOUT;
    const char *docroot = "./www";

    /* Parse arguments */
    int opt;
    while ((opt = getopt(argc, argv, "p:t:d:T:vh")) != -1) {
        switch (opt) {
            case 'p': port    = (uint16_t)atoi(optarg); break;
            case 't': threads = atoi(optarg);           break;
            case 'd': docroot = optarg;                 break;
            case 'T': timeout = atoi(optarg);           break;
            case 'v': g_log_level = LOG_DEBUG;          break;
            case 'h': print_usage(argv[0]); return 0;
            default:  print_usage(argv[0]); return 1;
        }
    }

    /* Resolve docroot to absolute path */
    char resolved_root[MAX_PATH_LEN];
    if (realpath(docroot, resolved_root)) {
        docroot = resolved_root;
    }

    /* Setup signal handlers */
    signal(SIGINT,  signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);  /* ignore broken pipes */

    /* Initialize stats */
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.start_time = time(NULL);

    /* Set up router with built-in API routes */
    router_t router;
    router_init(&router);
    ROUTE_GET(&router, "/api/status",      handle_status, NULL);
    ROUTE_GET(&router, "/api/echo",        handle_echo,   NULL);
    ROUTE_ANY(&router, "/api/echo",        handle_echo,   NULL);
    ROUTE_GET(&router, "/api/hello/:name", handle_hello,  NULL);

    /* Start worker pool */
    worker_pool_t pool;
    if (worker_pool_start(&pool, threads, &router, docroot, timeout) != HTTP_OK) {
        LOG(LOG_ERROR, "Failed to start worker pool");
        return 1;
    }

    /* Start TCP server */
    tcp_server_t server;
    if (tcp_server_init(&server, port, DEFAULT_BACKLOG) != HTTP_OK) {
        worker_pool_stop(&pool);
        return 1;
    }

    printf("\n");
    printf("  ForgeHTTP Server v1.0\n");
    printf("  ─────────────────────\n");
    printf("  Listening:  http://localhost:%d\n", port);
    printf("  Threads:    %d\n", threads);
    printf("  Doc root:   %s\n", docroot);
    printf("  Timeout:    %ds\n", timeout);
    printf("\n");
    fflush(stdout);

    /* Accept loop */
    while (g_running) {
        int   client_fd;
        char  client_ip[64];
        int   client_port;

        http_result_t rc = tcp_server_accept(&server, &client_fd,
                                              client_ip, sizeof(client_ip),
                                              &client_port);
        if (rc != HTTP_OK) {
            if (!g_running) break;
            continue;
        }

        LOG(LOG_DEBUG, "Accepted connection from %s:%d", client_ip, client_port);

        connection_t conn = {
            .fd          = client_fd,
            .client_port = client_port,
        };
        safe_strcpy(conn.client_ip, client_ip, sizeof(conn.client_ip));

        worker_pool_submit(&pool, &conn);
    }

    /* Graceful shutdown */
    LOG(LOG_INFO, "Shutting down...");
    tcp_server_close(&server);
    worker_pool_stop(&pool);

    printf("\nTotal requests served: %llu\n",
           (unsigned long long)atomic_load(&g_stats.total_requests));

    return 0;
}
