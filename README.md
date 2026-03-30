# ForgeHTTP

An HTTP/1.1 server built from scratch in C — no frameworks, no libraries, just POSIX sockets and pthreads.

ForgeHTTP implements the core components of a production web server: TCP socket management, HTTP/1.1 request parsing, a thread pool with a lock-free connection queue, request routing with path parameters, static file serving with MIME detection and cache headers, and keep-alive connection handling — all in ~3,500 lines of C.

## Features

- **TCP Socket Server** — Non-blocking accept loop with configurable backlog and port reuse
- **HTTP/1.1 Parser** — Hand-written parser supporting all standard methods (GET, POST, PUT, DELETE, HEAD, OPTIONS, PATCH), headers, query strings, and request bodies
- **Thread Pool** — Fixed-size pool with a bounded ring-buffer queue, mutex/condvar synchronization, and graceful shutdown
- **Request Router** — Pattern matching with exact paths, path parameters (`:id`), and wildcards (`*`), with method filtering and user data passthrough
- **Static File Server** — MIME type detection (35+ types), directory index fallback, `Last-Modified` / `If-Modified-Since` (304 Not Modified), `Cache-Control` headers, and path traversal prevention
- **Keep-Alive** — HTTP/1.1 persistent connections with configurable timeouts
- **Server Stats** — Atomic counters for requests, connections, bytes sent/received, exposed via `/api/status`
- **Graceful Shutdown** — SIGINT/SIGTERM handling with clean thread pool teardown

## Architecture

```
                    ┌─────────────────┐
                    │   TCP Accept    │  Main thread: accept() loop
                    │     Loop        │
                    └────────┬────────┘
                             │ connection_t
                    ┌────────▼────────┐
                    │  Connection     │  Bounded ring buffer
                    │    Queue        │  mutex + condvar
                    └────────┬────────┘
               ┌─────────┬──┴──┬─────────┐
               ▼          ▼     ▼          ▼
          ┌─────────┐┌─────────┐┌─────────┐┌─────────┐
          │Worker #1││Worker #2││Worker #3││Worker #4│  pthread pool
          └────┬────┘└────┬────┘└────┬────┘└────┬────┘
               │          │          │          │
          ┌────▼──────────▼──────────▼──────────▼────┐
          │          HTTP Parser                      │  Request line +
          │    Method · URI · Headers · Body          │  headers + body
          └─────────────────┬────────────────────────┘
                            │ http_request_t
                    ┌───────▼───────┐
                    │    Router     │  Pattern matching
                    │  match path   │  :params, wildcards
                    └───┬───────┬──┘
                        │       │
              ┌─────────▼┐  ┌──▼──────────┐
              │ API Route │  │Static Files │  MIME, caching,
              │ Handlers  │  │   Server    │  index fallback
              └─────────┬┘  └──┬──────────┘
                        │      │
                    ┌───▼──────▼───┐
                    │  Response    │  Status + headers + body
                    │  Serializer  │  → raw bytes → socket
                    └──────────────┘
```

## Build

Requires a C11 compiler (GCC, Clang) and pthreads (standard on Linux/macOS).

```bash
make          # Build forgehttp binary
make test     # Build and run test suite (18 tests)
make clean    # Remove build artifacts
```

## Usage

```bash
./forgehttp                          # Start on port 8080, serve ./www
./forgehttp -p 3000                  # Custom port
./forgehttp -p 3000 -d /var/www      # Custom document root
./forgehttp -t 16                    # 16 worker threads
./forgehttp -T 60                    # 60-second connection timeout
./forgehttp -v                       # Verbose logging
```

### Options

| Flag | Description | Default |
|------|-------------|---------|
| `-p PORT` | Listen port | 8080 |
| `-t THREADS` | Worker threads | 8 |
| `-d DIR` | Static file root directory | `./www` |
| `-T TIMEOUT` | Connection timeout (seconds) | 30 |
| `-v` | Debug-level logging | off |
| `-h` | Show help | — |

### Example Session

```bash
$ ./forgehttp -p 3000 -d ./www

  ForgeHTTP Server v1.0
  ─────────────────────
  Listening:  http://localhost:3000
  Threads:    8
  Doc root:   /path/to/www
  Timeout:    30s

# In another terminal:
$ curl http://localhost:3000/
<!DOCTYPE html>...

$ curl http://localhost:3000/api/status
{
  "server": "ForgeHTTP/1.0",
  "status": "running",
  "uptime": "0d 0h 2m 15s",
  "total_requests": 42,
  "active_connections": 1,
  "bytes_sent": 156800,
  "bytes_received": 8400,
  "errors": 0
}

$ curl http://localhost:3000/api/hello/Brandon
{"message": "Hello, Brandon!"}

$ curl -X POST -d '{"key":"value"}' http://localhost:3000/api/echo
{
  "method": "POST",
  "path": "/api/echo",
  "query": "",
  "version": "HTTP/1.1",
  "client_ip": "127.0.0.1",
  "headers": {
    "Host": "localhost:3000",
    "Content-Type": "application/x-www-form-urlencoded",
    "Content-Length": "15"
  },
  "body_length": 15
}
```

## Built-in API Routes

| Method | Path | Description |
|--------|------|-------------|
| `GET` | `/api/status` | Server stats: uptime, requests, bytes, connections |
| `GET/POST/...` | `/api/echo` | Echo back the full request as JSON |
| `GET` | `/api/hello/:name` | Greeting with path parameter extraction |

## Router Patterns

Register custom routes with exact paths, parameters, or wildcards:

```c
// Exact match
ROUTE_GET(&router, "/api/users", handle_list_users, NULL);

// Path parameters — extracted into path_params_t
ROUTE_GET(&router, "/api/users/:id", handle_get_user, NULL);
ROUTE_GET(&router, "/api/users/:id/posts/:post_id", handle_get_post, NULL);

// Wildcard — matches everything under the prefix
ROUTE_GET(&router, "/assets/*", handle_assets, NULL);

// Any HTTP method
ROUTE_ANY(&router, "/api/echo", handle_echo, NULL);

// Handler signature
void my_handler(const http_request_t *req,
                const path_params_t *params,
                http_response_t *res,
                void *user_data) {
    const char *id = params_get(params, "id");
    http_response_set_body_str(res, "OK", "text/plain");
}
```

## Static File Serving

ForgeHTTP serves static files from the document root with:

- **35+ MIME types** — HTML, CSS, JS, JSON, images, fonts, audio, video, archives
- **Directory index** — Automatically serves `index.html` for directory requests
- **Cache headers** — `Last-Modified` and `Cache-Control` for static assets
- **304 Not Modified** — Responds to `If-Modified-Since` to save bandwidth
- **Path traversal protection** — Blocks `../` escape attempts

## HTTP Support

### Methods
GET, POST, PUT, DELETE, HEAD, OPTIONS, PATCH

### Status Codes
200, 201, 204, 301, 302, 304, 400, 403, 404, 405, 408, 413, 414, 500, 501, 503

### Features
- HTTP/1.1 persistent connections (keep-alive)
- HTTP/1.0 compatibility (Connection: close default)
- URL decoding (percent-encoding and `+` for spaces)
- Content-Length body parsing
- Case-insensitive header lookup

## Project Structure

```
forgehttp/
├── include/
│   ├── common.h     # Types, constants, logging macros
│   ├── http.h       # Request/response types, parser
│   ├── net.h        # TCP server, socket I/O
│   ├── router.h     # Route matching, path params
│   ├── worker.h     # Thread pool, connection queue
│   └── static.h     # Static file server, MIME types
├── src/
│   ├── main.c       # Entry point, CLI, built-in routes
│   ├── http/
│   │   └── http.c        # HTTP parser + response builder
│   ├── net/
│   │   └── net.c         # TCP server + socket I/O
│   ├── router/
│   │   └── router.c      # Pattern matching router
│   ├── worker/
│   │   └── worker.c      # Thread pool + request handling
│   └── static/
│       └── static.c      # Static file server + MIME
├── tests/
│   └── test_main.c  # 18-test suite
├── www/
│   └── index.html   # Default landing page
├── Makefile
└── README.md
```

## License

MIT
