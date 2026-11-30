#ifndef CAFESORT_HTTP_CLIENT_H
#define CAFESORT_HTTP_CLIENT_H

#include <stddef.h>
#include <stdint.h>

#define CAFESORT_HTTP_REQUEST_HEAD_MAX 1024
#define CAFESORT_HTTP_RESPONSE_MAX 1024

/* Resultado de un POST. */
typedef enum {
    CAFESORT_HTTP_OK = 0,       /* 2xx o 409: entregado (o duplicado) */
    CAFESORT_HTTP_REJECTED,     /* otro 4xx: descarte permanente */
    CAFESORT_HTTP_RETRY,        /* 5xx, timeout, red o respuesta truncada */
    CAFESORT_HTTP_BAD_REQUEST   /* error local (argumentos, cabecera excesiva) */
} cafesort_http_result_t;

typedef struct {
    int connect_timeout_ms; /* 500 por diseño */
    int io_timeout_ms;      /* 1000 por diseño */
} cafesort_http_timeouts_t;

/* Arma la cabecera HTTP/1.1 (Host, Content-Type, Content-Length,
 * Connection: close) en un buffer del llamador. Devuelve su longitud o -1. */
int cafesort_http_build_head(char *out, size_t out_size, const char *host,
                             uint16_t port, const char *path,
                             size_t body_len);

/* Interpreta una respuesta completa o parcial: rellena *status y devuelve el
 * resultado. Una respuesta sin linea de estado o con cuerpo menor que su
 * Content-Length cuenta como truncada (RETRY). */
cafesort_http_result_t cafesort_http_parse_response(const char *data,
                                                    size_t len, int *status);

/* POST bloqueante con timeouts; usa solo buffers de pila. *status=0 si no
 * hubo respuesta. Ignora SIGPIPE via MSG_NOSIGNAL. */
cafesort_http_result_t cafesort_http_post(const char *host, uint16_t port,
                                          const char *path, const char *body,
                                          size_t body_len,
                                          const cafesort_http_timeouts_t *t,
                                          int *status);

#endif
