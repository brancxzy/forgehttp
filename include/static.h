/*
 * static.h — static file server declarations
 *
 * Serves files from a root directory with:
 *   - MIME type detection based on file extension
 *   - Directory index (index.html)
 *   - Path traversal prevention (no ../ escape)
 *   - Last-Modified / If-Modified-Since (304 Not Modified)
 *   - Content-Length
 */

#ifndef FORGEHTTP_STATIC_H
#define FORGEHTTP_STATIC_H

#include "http.h"

/* Serve a static file. Writes the response (200, 304, 403, or 404).
 * `root` is the base directory for serving files.
 * `path` is the URL path (already URL-decoded). */
void static_file_serve(const char *root, const char *path,
                       const http_request_t *req, http_response_t *res);

/* Get MIME type for a file extension. Returns "application/octet-stream" if unknown. */
const char *mime_type_for(const char *path);

#endif /* FORGEHTTP_STATIC_H */
