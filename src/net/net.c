/*
 * net.c — TCP server socket and I/O helpers
 */

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include "net.h"

/* ─── TCP Server ────────────────────────────────────────────────────────── */

http_result_t tcp_server_init(tcp_server_t *srv, uint16_t port, int backlog) {
    srv->port    = port;
    srv->backlog = backlog;

    srv->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv->listen_fd < 0) {
        LOG(LOG_ERROR, "socket(): %s", strerror(errno));
        return HTTP_ERR_IO;
    }

    /* Allow port reuse */
    int opt = 1;
    setsockopt(srv->listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#ifdef SO_REUSEPORT
    setsockopt(srv->listen_fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));
#endif

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);

    if (bind(srv->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        LOG(LOG_ERROR, "bind(port %d): %s", port, strerror(errno));
        close(srv->listen_fd);
        return HTTP_ERR_IO;
    }

    if (listen(srv->listen_fd, backlog) < 0) {
        LOG(LOG_ERROR, "listen(): %s", strerror(errno));
        close(srv->listen_fd);
        return HTTP_ERR_IO;
    }

    LOG(LOG_INFO, "Listening on port %d (backlog=%d)", port, backlog);
    return HTTP_OK;
}

http_result_t tcp_server_accept(tcp_server_t *srv, int *client_fd,
                                 char *client_ip, size_t ip_len, int *client_port) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);

    *client_fd = accept(srv->listen_fd, (struct sockaddr *)&client_addr, &addr_len);
    if (*client_fd < 0) {
        if (errno == EINTR) return HTTP_ERR_TIMEOUT;
        LOG(LOG_ERROR, "accept(): %s", strerror(errno));
        return HTTP_ERR_IO;
    }

    inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, (socklen_t)ip_len);
    *client_port = ntohs(client_addr.sin_port);

    return HTTP_OK;
}

void tcp_server_close(tcp_server_t *srv) {
    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        srv->listen_fd = -1;
    }
}

/* ─── Socket I/O ────────────────────────────────────────────────────────── */

void net_set_timeout(int fd, int timeout_sec) {
    struct timeval tv;
    tv.tv_sec  = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

ssize_t net_read(int fd, uint8_t *buf, size_t max_len, int timeout_sec) {
    if (timeout_sec > 0) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int ret = poll(&pfd, 1, timeout_sec * 1000);
        if (ret <= 0) return (ret == 0) ? 0 : -1;  /* timeout or error */
    }

    ssize_t n;
    do {
        n = read(fd, buf, max_len);
    } while (n < 0 && errno == EINTR);

    return n;
}

int net_write_all(int fd, const uint8_t *buf, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, buf + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}
