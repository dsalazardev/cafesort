#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "telemetry/http_client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

int cafesort_http_build_head(char *out, size_t out_size, const char *host,
                             uint16_t port, const char *path,
                             size_t body_len)
{
    int length;

    if (out == NULL || out_size == 0 || host == NULL || path == NULL) {
        return -1;
    }
    length = snprintf(out, out_size,
                      "POST %s HTTP/1.1\r\n"
                      "Host: %s:%u\r\n"
                      "User-Agent: cafesort-fw\r\n"
                      "Content-Type: application/json\r\n"
                      "Content-Length: %lu\r\n"
                      "Connection: close\r\n"
                      "\r\n",
                      path, host, (unsigned)port, (unsigned long)body_len);
    if (length < 0 || (size_t)length >= out_size) {
        return -1;
    }
    return length;
}

static const char *find_header_end(const char *data, size_t len)
{
    for (size_t i = 0; i + 3 < len; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' &&
            data[i + 3] == '\n') {
            return data + i + 4;
        }
    }
    return NULL;
}

/* Busca "Content-Length:" sin distinguir mayusculas dentro de las cabeceras. */
static long content_length(const char *headers, size_t len)
{
    static const char name[] = "content-length:";
    const size_t name_len = sizeof(name) - 1;

    for (size_t i = 0; i + name_len <= len; i++) {
        if ((i == 0 || headers[i - 1] == '\n') &&
            strncasecmp(headers + i, name, name_len) == 0) {
            const char *p = headers + i + name_len;
            long value = 0;
            int digits = 0;
            while (p < headers + len && (*p == ' ' || *p == '\t')) {
                p++;
            }
            while (p < headers + len && *p >= '0' && *p <= '9') {
                value = value * 10 + (*p - '0');
                digits++;
                p++;
            }
            return digits > 0 ? value : -1;
        }
    }
    return -1;
}

cafesort_http_result_t cafesort_http_parse_response(const char *data,
                                                    size_t len, int *status)
{
    const char *body;
    long expected;
    int code = 0;

    if (status != NULL) {
        *status = 0;
    }
    if (data == NULL || len < 12 || strncmp(data, "HTTP/1.", 7) != 0) {
        return CAFESORT_HTTP_RETRY;
    }
    if (data[8] != ' ' || data[9] < '1' || data[9] > '5' || data[10] < '0' ||
        data[10] > '9' || data[11] < '0' || data[11] > '9') {
        return CAFESORT_HTTP_RETRY;
    }
    code = (data[9] - '0') * 100 + (data[10] - '0') * 10 + (data[11] - '0');
    if (status != NULL) {
        *status = code;
    }
    body = find_header_end(data, len);
    if (body == NULL) {
        return CAFESORT_HTTP_RETRY; /* cabeceras incompletas: truncada */
    }
    expected = content_length(data, (size_t)(body - data));
    if (expected >= 0 && (size_t)expected > len - (size_t)(body - data)) {
        return CAFESORT_HTTP_RETRY; /* cuerpo truncado */
    }
    if ((code >= 200 && code < 300) || code == 409) {
        return CAFESORT_HTTP_OK;
    }
    if (code >= 400 && code < 500) {
        return CAFESORT_HTTP_REJECTED;
    }
    return CAFESORT_HTTP_RETRY;
}

static int connect_with_timeout(int fd, const struct sockaddr_in *addr,
                                int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int rc;

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        return -1;
    }
    rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
    if (rc != 0) {
        struct pollfd pfd;
        int err = 0;
        socklen_t err_len = sizeof(err);

        if (errno != EINPROGRESS) {
            return -1;
        }
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        do {
            rc = poll(&pfd, 1, timeout_ms);
        } while (rc < 0 && errno == EINTR);
        if (rc <= 0) {
            return -1; /* timeout o error */
        }
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) != 0 ||
            err != 0) {
            return -1;
        }
    }
    return fcntl(fd, F_SETFL, flags) == 0 ? 0 : -1;
}

static int send_all(int fd, const char *data, size_t len)
{
    size_t sent = 0;

    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1; /* incluye EAGAIN por SO_SNDTIMEO */
        }
        if (n == 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

cafesort_http_result_t cafesort_http_post(const char *host, uint16_t port,
                                          const char *path, const char *body,
                                          size_t body_len,
                                          const cafesort_http_timeouts_t *t,
                                          int *status)
{
    char head[CAFESORT_HTTP_REQUEST_HEAD_MAX];
    char response[CAFESORT_HTTP_RESPONSE_MAX];
    size_t received = 0;
    struct sockaddr_in addr;
    struct timeval tv;
    int head_len;
    int fd;
    int connect_ms = t != NULL ? t->connect_timeout_ms : 500;
    int io_ms = t != NULL ? t->io_timeout_ms : 1000;
    cafesort_http_result_t result;

    if (status != NULL) {
        *status = 0;
    }
    if (host == NULL || path == NULL || (body == NULL && body_len > 0)) {
        return CAFESORT_HTTP_BAD_REQUEST;
    }
    head_len = cafesort_http_build_head(head, sizeof(head), host, port, path,
                                        body_len);
    if (head_len < 0) {
        return CAFESORT_HTTP_BAD_REQUEST;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        return CAFESORT_HTTP_BAD_REQUEST;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return CAFESORT_HTTP_RETRY;
    }
    tv.tv_sec = io_ms / 1000;
    tv.tv_usec = (io_ms % 1000) * 1000;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (connect_with_timeout(fd, &addr, connect_ms) != 0 ||
        send_all(fd, head, (size_t)head_len) != 0 ||
        (body_len > 0 && send_all(fd, body, body_len) != 0)) {
        close(fd);
        return CAFESORT_HTTP_RETRY;
    }

    /* Lee hasta cierre, buffer lleno o timeout de recepcion. */
    while (received < sizeof(response)) {
        ssize_t n = recv(fd, response + received, sizeof(response) - received,
                         0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break; /* timeout: se evalua lo recibido */
        }
        if (n == 0) {
            break;
        }
        received += (size_t)n;
        {
            const char *body_start = find_header_end(response, received);
            if (body_start != NULL) {
                long expected = content_length(
                    response, (size_t)(body_start - response));
                if (expected >= 0 &&
                    received - (size_t)(body_start - response) >=
                        (size_t)expected) {
                    break; /* respuesta completa */
                }
            }
        }
    }
    close(fd);
    result = cafesort_http_parse_response(response, received, status);
    return result;
}
