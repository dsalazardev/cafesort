#ifndef CAFESORT_TCP_SERVER_H
#define CAFESORT_TCP_SERVER_H

#include "net/frame_proto.h"

#include <signal.h>
#include <stddef.h>
#include <stdint.h>

#define FRAME_ERR_TIMEOUT (-5)
#define FRAME_ERR_EOF (-6)
#define FRAME_ERR_IO (-7)
#define FRAME_ERR_STOP (-8)

typedef struct {
    int listen_fd;
    uint16_t port;
} tcp_server_t;

typedef struct {
    int fd;
    uint8_t buf[8192];
    size_t pos;
    size_t len;
} tcp_reader_t;

int tcp_server_open(tcp_server_t *server, uint16_t port);
uint16_t tcp_server_port(const tcp_server_t *server);
/* 0 = accepted, -1 = error, -2 = stop requested. */
int tcp_server_accept(tcp_server_t *server, int *client_fd,
                      volatile sig_atomic_t *stop);
void tcp_server_close_client(int fd);
void tcp_server_close(tcp_server_t *server);

void tcp_reader_init(tcp_reader_t *reader, int fd);
/* Returns FRAME_OK, a frame_parser error, or FRAME_ERR_* above. */
frame_result_t tcp_reader_read_frame(tcp_reader_t *reader,
                                     frame_parser_t *parser,
                                     frame_view_t *view,
                                     volatile sig_atomic_t *stop);

#endif
