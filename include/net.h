/*
 * net.h — TCP server socket declarations
 *
 * Manages the listening socket: bind, listen, accept.
 * Provides non-blocking I/O helpers for reading/writing HTTP data.
 */

#ifndef FORGEHTTP_NET_H
#define FORGEHTTP_NET_H

#include "common.h"

/* ─── TCP Server ────────────────────────────────────────────────────────── */

typedef struct {
    int       listen_fd;
    uint16_t  port;
    int       backlog;
} tcp_server_t;

http_result_t tcp_server_init(tcp_server_t *srv, uint16_t port, int backlog);
http_result_t tcp_server_accept(tcp_server_t *srv, int *client_fd,
                                 char *client_ip, size_t ip_len, int *client_port);
void          tcp_server_close(tcp_server_t *srv);

/* ─── Socket I/O helpers ────────────────────────────────────────────────── */

/* Read up to `max_len` bytes from fd into buf. Returns bytes read, 0 on EOF,
 * -1 on error. Handles EINTR. */
ssize_t net_read(int fd, uint8_t *buf, size_t max_len, int timeout_sec);

/* Write exactly `len` bytes to fd. Returns 0 on success, -1 on error. */
int net_write_all(int fd, const uint8_t *buf, size_t len);

/* Set socket timeout for reads/writes */
void net_set_timeout(int fd, int timeout_sec);

#endif /* FORGEHTTP_NET_H */
