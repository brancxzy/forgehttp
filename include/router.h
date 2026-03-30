/*
 * router.h — request router declarations
 *
 * Maps HTTP method + path patterns to handler functions.
 * Supports:
 *   - Exact path matching:    /api/status
 *   - Prefix matching:        /api/ *  (wildcard)
 *   - Path parameters:        /api/users/:id
 *   - Method filtering:       GET, POST, etc.
 *
 * Routes are matched in registration order (first match wins).
 */

#ifndef FORGEHTTP_ROUTER_H
#define FORGEHTTP_ROUTER_H

#include "http.h"

#define MAX_ROUTES       128
#define MAX_PATH_PARAMS  8
#define MAX_PARAM_NAME   64
#define MAX_PARAM_VALUE  256

/* ─── Path parameters ───────────────────────────────────────────────────── */

typedef struct {
    char name[MAX_PARAM_NAME];
    char value[MAX_PARAM_VALUE];
} path_param_t;

typedef struct {
    path_param_t params[MAX_PATH_PARAMS];
    int          num_params;
} path_params_t;

/* Look up a path parameter by name. Returns NULL if not found. */
const char *params_get(const path_params_t *p, const char *name);

/* ─── Route handler ─────────────────────────────────────────────────────── */

/*
 * A handler receives the parsed request, extracted path params, and
 * writes its output into the response struct.
 * user_data is the pointer passed during route registration.
 */
typedef void (*route_handler_t)(const http_request_t *req,
                                const path_params_t *params,
                                http_response_t *res,
                                void *user_data);

/* ─── Route definition ──────────────────────────────────────────────────── */

typedef struct {
    http_method_t   method;        /* METHOD_UNKNOWN = match any method */
    char            pattern[MAX_PATH_LEN];
    route_handler_t handler;
    void           *user_data;
} route_t;

/* ─── Router ────────────────────────────────────────────────────────────── */

typedef struct {
    route_t  routes[MAX_ROUTES];
    int      num_routes;
} router_t;

void router_init(router_t *r);

/* Register a route. method=METHOD_UNKNOWN matches any method. */
http_result_t router_add(router_t *r, http_method_t method,
                          const char *pattern, route_handler_t handler,
                          void *user_data);

/* Convenience macros */
#define ROUTE_GET(r, pat, h, d)    router_add(r, METHOD_GET, pat, h, d)
#define ROUTE_POST(r, pat, h, d)   router_add(r, METHOD_POST, pat, h, d)
#define ROUTE_PUT(r, pat, h, d)    router_add(r, METHOD_PUT, pat, h, d)
#define ROUTE_DELETE(r, pat, h, d) router_add(r, METHOD_DELETE, pat, h, d)
#define ROUTE_ANY(r, pat, h, d)    router_add(r, METHOD_UNKNOWN, pat, h, d)

/*
 * Match a request against registered routes.
 * If a match is found, sets *out_handler, *out_params, *out_user_data.
 * Returns true if matched, false otherwise.
 */
bool router_match(const router_t *r, http_method_t method, const char *path,
                  route_handler_t *out_handler, path_params_t *out_params,
                  void **out_user_data);

#endif /* FORGEHTTP_ROUTER_H */
