#include "core/serve.h"
#include "net/frame_proto.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TEST_FRAMES 100

extern unsigned test_create_mem_calls;
extern unsigned test_set_io_mem_calls;
extern unsigned test_run_calls;
extern unsigned test_close_calls;
extern unsigned test_malloc_calls;

static uint8_t g_jpeg[512 * 1024];
static int g_json;

static void sleep_us(long usec)
{
    struct timespec ts;
    ts.tv_sec = usec / 1000000;
    ts.tv_nsec = (usec % 1000000) * 1000;
    nanosleep(&ts, NULL);
}

static int read_jpeg(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long len;

    if (f == NULL) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    len = ftell(f);
    if (len <= 0 || (size_t)len > sizeof(g_jpeg) || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    if (fread(g_jpeg, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        return -1;
    }
    fclose(f);
    *size = (size_t)len;
    return 0;
}

static int pick_port(void)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int port = 0;

    if (fd < 0) {
        return 0;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 &&
        getsockname(fd, (struct sockaddr *)&addr, &len) == 0) {
        port = ntohs(addr.sin_port);
    }
    close(fd);
    return port;
}

static void *serve_thread(void *arg)
{
    int rc;
    int port = (int)(intptr_t)arg;
    rc = cafesort_serve("stub.rknn", (uint16_t)port, TEST_FRAMES, NULL, g_json);
    return (void *)(intptr_t)rc;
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

int main(int argc, char **argv)
{
    const char *fixture = argc > 1 ? argv[1] : NULL;
    size_t jpeg_len = 0;
    uint8_t *frame;
    pthread_t server;
    int fd = -1;
    int port;
    void *server_rc = NULL;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (fixture != NULL && strcmp(fixture, "--listen") == 0) {
        port = pick_port();
        if (port <= 0) {
            return 1;
        }
        if (argc > 2 && strcmp(argv[2], "--json") == 0) {
            g_json = 1;
        }
        return cafesort_serve("stub.rknn", (uint16_t)port, 0, NULL, g_json);
    }
    if (argc > 2 && strcmp(argv[2], "--json") == 0) {
        g_json = 1;
    }
    port = pick_port();
    if (fixture == NULL || read_jpeg(fixture, &jpeg_len) != 0) {
        fprintf(stderr, "test_serve: falta el fixture JPEG\n");
        return 1;
    }
    if (port <= 0) {
        fprintf(stderr, "test_serve: no pude elegir puerto\n");
        return 1;
    }
    frame = malloc(4 + FRAME_POST_LENGTH + jpeg_len);
    if (frame == NULL) {
        return 1;
    }
    if (pthread_create(&server, NULL, serve_thread, (void *)(intptr_t)port) != 0) {
        free(frame);
        return 1;
    }

    for (int attempt = 0; attempt < 100 && fd < 0; attempt++) {
        struct sockaddr_in addr;
        int candidate = socket(AF_INET, SOCK_STREAM, 0);
        if (candidate < 0) {
            break;
        }
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(candidate, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
            fd = candidate;
        } else {
            close(candidate);
            sleep_us(20000);
        }
    }
    if (fd < 0) {
        fprintf(stderr, "test_serve: no pude conectar al servidor\n");
        pthread_join(server, &server_rc);
        free(frame);
        return 1;
    }
    test_malloc_calls = 0;
    test_run_calls = 0;
    test_close_calls = 0;

    for (int i = 0; i < TEST_FRAMES; i++) {
        uint64_t id = (uint64_t)(i + 1);
        size_t total;
        frame_write_be32(frame, (uint32_t)(FRAME_POST_LENGTH + jpeg_len));
        frame[4] = FRAME_VERSION;
        frame_write_be64(frame + 5, id);
        frame_write_be64(frame + 13, id * 100);
        memcpy(frame + 21, g_jpeg, jpeg_len);
        total = 4 + FRAME_POST_LENGTH + jpeg_len;
        if (send_all(fd, frame, total) != 0) {
            fprintf(stderr, "test_serve: envio fallo en frame %d\n", i);
            close(fd);
            pthread_join(server, &server_rc);
            free(frame);
            return 1;
        }
        sleep_us(20000);
    }
    close(fd);
    pthread_join(server, &server_rc);
    free(frame);

    if ((intptr_t)server_rc != 0) {
        fprintf(stderr, "test_serve: serve devolvio %ld\n",
                (long)(intptr_t)server_rc);
        return 1;
    }
    if (test_create_mem_calls != 1 || test_set_io_mem_calls != 6 ||
        test_run_calls != TEST_FRAMES || test_close_calls != 1 ||
        test_malloc_calls != 0) {
        fprintf(stderr,
                "test_serve: contadores create=%u set=%u run=%u close=%u malloc=%u\n",
                test_create_mem_calls, test_set_io_mem_calls,
                test_run_calls, test_close_calls, test_malloc_calls);
        return 1;
    }
    printf("test_serve: OK (%d frames, create=%u set=%u run=%u close=%u malloc=%u)\n",
           TEST_FRAMES, test_create_mem_calls, test_set_io_mem_calls,
           test_run_calls, test_close_calls, test_malloc_calls);
    return 0;
}
