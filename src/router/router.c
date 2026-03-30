/*
 * router.c — HTTP request router
 *
 * Matches incoming request paths against registered route patterns.
 * Supports exact match, prefix wildcards, and path parameters
 * (/users/:id).
 */

#include "router.h"

/* ─── Path parameters ───────────────────────────────────────────────────── */

const char *params_get(const path_params_t *p, const char *name) {
    for (int i = 0; i < p->num_params; i++) {
        if (strcmp(p->params[i].name, name) == 0)
            return p->params[i].value;
    }
    return NULL;
}

/* ─── Router init ───────────────────────────────────────────────────────── */

void router_init(router_t *r) {
    memset(r, 0, sizeof(router_t));
}

http_result_t router_add(router_t *r, http_method_t method,
                          const char *pattern, route_handler_t handler,
                          void *user_data) {
    if (r->num_routes >= MAX_ROUTES) return HTTP_ERR_FULL;

    route_t *route = &r->routes[r->num_routes];
    route->method   = method;
    route->handler  = handler;
    route->user_data = user_data;
    safe_strcpy(route->pattern, pattern, MAX_PATH_LEN);

    r->num_routes++;
    return HTTP_OK;
}

/* ─── Pattern matching ──────────────────────────────────────────────────── */

/*
 * Match a URL path against a pattern. Patterns can contain:
 *   - Exact segments:    /api/status
 *   - Wildcards:         /static/ *  (matches everything under prefix)
 *   - Parameters:        /users/:id (captures the segment as a named param)
 *
 * Returns true if matched. Extracted params are written to `params`.
 */
static bool match_pattern(const char *pattern, const char *path,
                           path_params_t *params) {
    params->num_params = 0;

    const char *pp = pattern;
    const char *up = path;

    while (*pp && *up) {
        if (*pp == '/' && *up == '/') {
            pp++; up++;
            continue;
        }

        /* Find the end of this segment in both pattern and path */
        const char *pp_end = strchr(pp, '/');
        const char *up_end = strchr(up, '/');
        if (!pp_end) pp_end = pp + strlen(pp);
        if (!up_end) up_end = up + strlen(up);

        int pp_seg_len = (int)(pp_end - pp);
        int up_seg_len = (int)(up_end - up);

        /* Wildcard: matches everything from here on */
        if (pp_seg_len == 1 && pp[0] == '*') {
            return true;
        }

        /* Parameter: capture this segment */
        if (pp[0] == ':') {
            if (params->num_params < MAX_PATH_PARAMS) {
                /* Parameter name (skip the colon) */
                int name_len = pp_seg_len - 1;
                if (name_len >= MAX_PARAM_NAME) name_len = MAX_PARAM_NAME - 1;
                memcpy(params->params[params->num_params].name, pp + 1, name_len);
                params->params[params->num_params].name[name_len] = '\0';

                /* Parameter value */
                if (up_seg_len >= MAX_PARAM_VALUE) up_seg_len = MAX_PARAM_VALUE - 1;
                memcpy(params->params[params->num_params].value, up, up_seg_len);
                params->params[params->num_params].value[up_seg_len] = '\0';

                params->num_params++;
            }
            pp = pp_end;
            up = up_end;
            continue;
        }

        /* Exact segment comparison */
        if (pp_seg_len != up_seg_len || strncmp(pp, up, pp_seg_len) != 0) {
            return false;
        }

        pp = pp_end;
        up = up_end;
    }

    /* Both must have been fully consumed (ignoring trailing slashes) */
    while (*pp == '/') pp++;
    while (*up == '/') up++;
    return (*pp == '\0' && *up == '\0');
}

/* ─── Route matching ────────────────────────────────────────────────────── */

bool router_match(const router_t *r, http_method_t method, const char *path,
                  route_handler_t *out_handler, path_params_t *out_params,
                  void **out_user_data) {
    for (int i = 0; i < r->num_routes; i++) {
        const route_t *route = &r->routes[i];

        /* Check method (METHOD_UNKNOWN matches any) */
        if (route->method != METHOD_UNKNOWN && route->method != method)
            continue;

        path_params_t params;
        if (match_pattern(route->pattern, path, &params)) {
            *out_handler   = route->handler;
            *out_params    = params;
            *out_user_data = route->user_data;
            return true;
        }
    }
    return false;
}
