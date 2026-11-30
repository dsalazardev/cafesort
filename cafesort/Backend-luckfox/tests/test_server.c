#include "net/frame_proto.h"
#include "net/tcp_server.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static uint8_t g_small_jpeg[1024];

static void sleep_us(long usec)
{
    struct timespec ts;
    ts.tv_sec = usec / 1000000;
    ts.tv_nsec = (usec % 1000000) * 1000;
    nanosleep(&ts, NULL);
}

static size_t build_small_frame(uint8_t *frame, uint64_t id)
{
    const size_t jpeg_len = sizeof(g_small_jpeg);
    frame_write_be32(frame, (uint32_t)(FRAME_POST_LENGTH + jpeg_len));
    frame[4] = FRAME_VERSION;
    frame_write_be64(frame + 5, id);
    frame_write_be64(frame + 13, id * 100);
    memset(frame + 21, 0x44, jpeg_len);
    return 4 + FRAME_POST_LENGTH + jpeg_len;
}

static int send_all(int fd, const uint8_t *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

typedef struct {
    uint16_t port;
    int frames;
    int start_delay_ms;
    int hold_ms;
    int rc;
} client_args_t;

static void *client_thread(void *arg)
{
    client_args_t *args = (client_args_t *)arg;
    struct sockaddr_in addr;
    uint8_t frame[4 + FRAME_POST_LENGTH + sizeof(g_small_jpeg)];
    int fd;

    if (args->start_delay_ms > 0) {
        sleep_us(args->start_delay_ms * 1000L);
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        args->rc = -1;
        return NULL;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(args->port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        args->rc = -2;
        return NULL;
    }
    for (int i = 0; i < args->frames; i++) {
        size_t len = build_small_frame(frame, (uint64_t)(i + 1));
        if (send_all(fd, frame, len) != 0) {
            close(fd);
            args->rc = -3;
            return NULL;
        }
    }
    if (args->hold_ms > 0) {
        sleep_us(args->hold_ms * 1000L);
    }
    close(fd);
    args->rc = 0;
    return NULL;
}

static int test_loopback_server(void)
{
    tcp_server_t server;
    client_args_t args;
    pthread_t client;
    int fd = -1;
    tcp_reader_t reader;
    frame_parser_t parser;
    frame_view_t view;
    uint8_t jpeg[4096];
    int count = 0;

    if (tcp_server_open(&server, 0) != 0) {
        fprintf(stderr, "test_server: no pude abrir el servidor\n");
        return 1;
    }
    memset(&args, 0, sizeof(args));
    args.port = tcp_server_port(&server);
    args.frames = 10;
    args.rc = -99;
    if (pthread_create(&client, NULL, client_thread, &args) != 0) {
        tcp_server_close(&server);
        fprintf(stderr, "test_server: no pude crear el cliente\n");
        return 1;
    }
    if (tcp_server_accept(&server, &fd, NULL) != 0) {
        pthread_join(client, NULL);
        tcp_server_close(&server);
        fprintf(stderr, "test_server: accept fallo\n");
        return 1;
    }
    tcp_reader_init(&reader, fd);
    for (int i = 0; i < args.frames; i++) {
        frame_parser_init(&parser, jpeg, sizeof(jpeg));
        if (tcp_reader_read_frame(&reader, &parser, &view, NULL) != FRAME_OK) {
            fprintf(stderr, "test_server: frame %d incompleto\n", i);
            close(fd);
            pthread_join(client, NULL);
            tcp_server_close(&server);
            return 1;
        }
        if (view.frame_id != (uint64_t)(i + 1)) {
            fprintf(stderr, "test_server: frame_id inesperado\n");
            close(fd);
            pthread_join(client, NULL);
            tcp_server_close(&server);
            return 1;
        }
        count++;
    }
    close(fd);
    pthread_join(client, NULL);
    tcp_server_close(&server);
    if (args.rc != 0 || count != 10) {
        fprintf(stderr, "test_server: loopback incorrecto rc=%d count=%d\n",
                args.rc, count);
        return 1;
    }
    return 0;
}

typedef struct {
    int fd;
    volatile sig_atomic_t *stop;
} drip_args_t;

static void *drip_thread(void *arg)
{
    drip_args_t *args = (drip_args_t *)arg;
    uint8_t byte = 0x55;
    for (int i = 0; i < 4 && !*args->stop; i++) {
        (void)send(args->fd, &byte, 1, MSG_NOSIGNAL);
        sleep_us(1500000);
    }
    return NULL;
}

static int test_slow_drip(void)
{
    int sv[2];
    tcp_reader_t reader;
    frame_parser_t parser;
    frame_view_t view;
    uint8_t jpeg[4096];
    volatile sig_atomic_t stop = 0;
    drip_args_t args;
    pthread_t writer;
    uint64_t started;
    uint64_t elapsed;
    frame_result_t result;

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        fprintf(stderr, "test_server: socketpair fallo\n");
        return 1;
    }
    args.fd = sv[0];
    args.stop = &stop;
    if (pthread_create(&writer, NULL, drip_thread, &args) != 0) {
        close(sv[0]);
        close(sv[1]);
        fprintf(stderr, "test_server: no pude crear el goteo\n");
        return 1;
    }
    tcp_reader_init(&reader, sv[1]);
    frame_parser_init(&parser, jpeg, sizeof(jpeg));
    started = (uint64_t)time(NULL);
    result = tcp_reader_read_frame(&reader, &parser, &view, &stop);
    elapsed = (uint64_t)time(NULL) - started;
    stop = 1;
    shutdown(sv[1], SHUT_RDWR);
    close(sv[1]);
    pthread_join(writer, NULL);
    close(sv[0]);
    if (result != FRAME_ERR_TIMEOUT || elapsed < 1 || elapsed > 4) {
        fprintf(stderr, "test_server: goteo lento result=%d elapsed=%llu\n",
                (int)result, (unsigned long long)elapsed);
        return 1;
    }
    return 0;
}

static int test_two_clients(void)
{
    tcp_server_t server;
    client_args_t first;
    client_args_t second;
    pthread_t first_thread;
    pthread_t second_thread;
    int fd = -1;
    tcp_reader_t reader;
    frame_parser_t parser;
    frame_view_t view;
    uint8_t jpeg[4096];

    if (tcp_server_open(&server, 0) != 0) {
        return 1;
    }
    memset(&first, 0, sizeof(first));
    first.port = tcp_server_port(&server);
    first.frames = 1;
    first.hold_ms = 500;
    memset(&second, 0, sizeof(second));
    second.port = first.port;
    second.frames = 1;
    second.start_delay_ms = 100;

    if (pthread_create(&first_thread, NULL, client_thread, &first) != 0 ||
        pthread_create(&second_thread, NULL, client_thread, &second) != 0) {
        tcp_server_close(&server);
        return 1;
    }

    if (tcp_server_accept(&server, &fd, NULL) != 0) {
        tcp_server_close(&server);
        return 1;
    }
    tcp_reader_init(&reader, fd);
    frame_parser_init(&parser, jpeg, sizeof(jpeg));
    if (tcp_reader_read_frame(&reader, &parser, &view, NULL) != FRAME_OK) {
        close(fd);
        tcp_server_close(&server);
        return 1;
    }
    close(fd);

    if (tcp_server_accept(&server, &fd, NULL) != 0) {
        tcp_server_close(&server);
        return 1;
    }
    tcp_reader_init(&reader, fd);
    frame_parser_init(&parser, jpeg, sizeof(jpeg));
    if (tcp_reader_read_frame(&reader, &parser, &view, NULL) != FRAME_OK) {
        close(fd);
        tcp_server_close(&server);
        return 1;
    }
    close(fd);
    pthread_join(first_thread, NULL);
    pthread_join(second_thread, NULL);
    tcp_server_close(&server);
    return (first.rc == 0 && second.rc == 0) ? 0 : 1;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    if (test_loopback_server() != 0) {
        return 1;
    }
    if (test_two_clients() != 0) {
        fprintf(stderr, "test_server: dos clientes fallo\n");
        return 1;
    }
    if (test_slow_drip() != 0) {
        return 1;
    }
    printf("test_server: OK (10 frames loopback, dos clientes, goteo lento timeout)\n");
    return 0;
}
