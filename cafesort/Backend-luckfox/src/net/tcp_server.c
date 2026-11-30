#include "net/tcp_server.h"
#include "util/time_util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define FRAME_DEADLINE_NS 2000000000ull
#define ACCEPT_POLL_MS 200
#define READ_POLL_MS 200

int tcp_server_open(tcp_server_t *server, uint16_t port)
{
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    int one = 1;

    if (server == NULL) {
        return -1;
    }
    memset(server, 0, sizeof(*server));
    server->listen_fd = -1;

    server->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server->listen_fd < 0) {
        return -1;
    }
    (void)setsockopt(server->listen_fd, SOL_SOCKET, SO_REUSEADDR,
                     &one, sizeof(one));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(server->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(server->listen_fd);
        server->listen_fd = -1;
        return -1;
    }
    if (listen(server->listen_fd, 1) != 0) {
        close(server->listen_fd);
        server->listen_fd = -1;
        return -1;
    }
    if (getsockname(server->listen_fd, (struct sockaddr *)&addr, &addr_len) != 0) {
        close(server->listen_fd);
        server->listen_fd = -1;
        return -1;
    }
    server->port = ntohs(addr.sin_port);
    return 0;
}

uint16_t tcp_server_port(const tcp_server_t *server)
{
    return server != NULL ? server->port : 0;
}

int tcp_server_accept(tcp_server_t *server, int *client_fd,
                      volatile sig_atomic_t *stop)
{
    struct pollfd pfd;
    int rc;
    int fd;
    int one = 1;

    if (server == NULL || client_fd == NULL || server->listen_fd < 0) {
        return -1;
    }

    for (;;) {
        if (stop != NULL && *stop) {
            return -2;
        }
        pfd.fd = server->listen_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        rc = poll(&pfd, 1, ACCEPT_POLL_MS);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (rc == 0) {
            continue;
        }
        if (pfd.revents & POLLIN) {
            fd = accept(server->listen_fd, NULL, NULL);
            if (fd < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            *client_fd = fd;
            return 0;
        }
    }
}

void tcp_server_close_client(int fd)
{
    if (fd >= 0) {
        close(fd);
    }
}

void tcp_server_close(tcp_server_t *server)
{
    if (server != NULL && server->listen_fd >= 0) {
        close(server->listen_fd);
        server->listen_fd = -1;
    }
}

void tcp_reader_init(tcp_reader_t *reader, int fd)
{
    if (reader == NULL) {
        return;
    }
    memset(reader, 0, sizeof(*reader));
    reader->fd = fd;
}

static int wait_for_data(tcp_reader_t *reader, uint64_t deadline,
                         volatile sig_atomic_t *stop)
{
    struct pollfd pfd;
    uint64_t now;
    uint64_t remaining;
    int timeout_ms;
    int rc;

    if (stop != NULL && *stop) {
        return FRAME_ERR_STOP;
    }
    now = cafesort_now_ns();
    if (deadline == 0) {
        deadline = now + FRAME_DEADLINE_NS;
    }
    remaining = deadline > now ? deadline - now : 0;
    timeout_ms = (int)(remaining / 1000000ull);
    if (timeout_ms <= 0) {
        return FRAME_ERR_TIMEOUT;
    }
    if (timeout_ms > READ_POLL_MS) {
        timeout_ms = READ_POLL_MS;
    }

    pfd.fd = reader->fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    rc = poll(&pfd, 1, timeout_ms);
    if (rc < 0) {
        if (errno == EINTR) {
            return 0;
        }
        return FRAME_ERR_IO;
    }
    if (rc == 0) {
        return (cafesort_now_ns() >= deadline) ? FRAME_ERR_TIMEOUT : 0;
    }
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        return FRAME_ERR_IO;
    }
    return (pfd.revents & POLLIN) ? 1 : 0;
}

frame_result_t tcp_reader_read_frame(tcp_reader_t *reader,
                                     frame_parser_t *parser,
                                     frame_view_t *view,
                                     volatile sig_atomic_t *stop)
{
    uint64_t deadline = cafesort_now_ns() + FRAME_DEADLINE_NS;

    if (reader == NULL || parser == NULL || reader->fd < 0) {
        return FRAME_ERR_IO;
    }

    for (;;) {
        if (stop != NULL && *stop) {
            return FRAME_ERR_STOP;
        }
        if (reader->pos < reader->len) {
            size_t used = 0;
            frame_result_t result;
            if (deadline == 0) {
                deadline = cafesort_now_ns() + FRAME_DEADLINE_NS;
            }
            result = frame_parser_feed(parser, reader->buf + reader->pos,
                                       reader->len - reader->pos, &used, view);
            reader->pos += used;
            if (result == FRAME_OK || result < FRAME_NEED_MORE) {
                return result;
            }
            if (reader->pos == reader->len) {
                reader->pos = 0;
                reader->len = 0;
            }
            continue;
        }

        {
            int ready = wait_for_data(reader, deadline, stop);
            ssize_t n;
            if (ready == FRAME_ERR_TIMEOUT || ready == FRAME_ERR_STOP ||
                ready == FRAME_ERR_IO) {
                return (frame_result_t)ready;
            }
            if (ready == 0) {
                continue;
            }
            n = recv(reader->fd, reader->buf, sizeof(reader->buf), 0);
            if (n == 0) {
                return FRAME_ERR_EOF;
            }
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return FRAME_ERR_IO;
            }
            reader->pos = 0;
            reader->len = (size_t)n;
            if (deadline == 0) {
                deadline = cafesort_now_ns() + FRAME_DEADLINE_NS;
            }
        }
    }
}
