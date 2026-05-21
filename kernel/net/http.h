#pragma once
#include <stdint.h>

/*
 * http.h — Simple blocking HTTP/HTTPS GET helper for kernel code.
 *
 * Both functions:
 *   - Resolve `host` via DNS
 *   - Connect (plain TCP or TLS)
 *   - Send a GET request with an optional extra header (or NULL)
 *   - Read the response into `out`; strip HTTP headers
 *   - Return body byte count, or -1 on error
 *
 * Extra headers (extra_hdr): passed verbatim e.g.
 *   "apikey: <anon_key>\r\nAuthorization: Bearer <anon_key>"
 * Pass NULL for no extra headers.
 */
int http_get(const char *host, const char *path, uint16_t port,
             const char *extra_hdr,
             char *out, int out_cap);

int https_get(const char *host, const char *path,
              const char *extra_hdr,
              char *out, int out_cap);
