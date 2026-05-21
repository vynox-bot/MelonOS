#pragma once
#include <stdint.h>
#include <stddef.h>

/*
 * Minimal TLS 1.3 client (ChaCha20-Poly1305 only, no cert verification).
 * One connection at a time (statically allocated).
 *
 * Usage:
 *   tls_conn_t *c = tls_connect("example.com", 443);
 *   if (!c) return;  // error
 *   tls_write(c, "GET / HTTP/1.0\r\n\r\n", 18);
 *   char buf[4096];
 *   int n = tls_read(c, buf, sizeof(buf), 5000);
 *   tls_close(c);
 */

typedef struct tls_conn tls_conn_t;

/* Connect and perform TLS 1.3 handshake.
 * Returns opaque handle on success, NULL on failure. */
tls_conn_t *tls_connect(const char *host, uint16_t port);

/* Send bytes.  Returns number of bytes sent, or <0 on error. */
int tls_write(tls_conn_t *c, const void *buf, int len);

/* Receive bytes (blocks up to timeout_ms).
 * Returns number of bytes received, or <0 on error / 0 on EOF. */
int tls_read(tls_conn_t *c, void *buf, int maxlen, int timeout_ms);

/* Close and free the connection. */
void tls_close(tls_conn_t *c);

/* Set to the step number where the last tls_connect failed (for debugging).
 * 1=DNS, 2=TCP, 3=malloc, 4=ClientHello, 5=ServerHello,
 * 6=server HS records, 7=Finished.
 * tls_error_substep gives detail when step==6:
 *   60=TCP recv fail, 61=server Alert, 62=wrong record type,
 *   63=record too short, 64=AEAD tag mismatch (wrong keys) */
extern int tls_error_step;
extern int tls_error_substep;
