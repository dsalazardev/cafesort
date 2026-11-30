#include "net/frame_proto.h"

#include <stdio.h>
#include <string.h>

static uint8_t g_frame[4 + FRAME_LENGTH_MAX];
static uint8_t g_out[FRAME_JPEG_MAX];

static size_t build_frame(uint8_t *frame, uint8_t version, uint64_t id,
                          uint64_t ts, size_t jpeg_len)
{
    frame_write_be32(frame, (uint32_t)(FRAME_POST_LENGTH + jpeg_len));
    frame[4] = version;
    frame_write_be64(frame + 5, id);
    frame_write_be64(frame + 13, ts);
    if (jpeg_len > 0) {
        memset(frame + 21, 0x5a, jpeg_len);
    }
    return 4 + FRAME_POST_LENGTH + jpeg_len;
}

int test_proto(void)
{
    frame_parser_t parser;
    frame_view_t view;
    size_t used = 0;
    size_t total;
    frame_result_t result;

    if (FRAME_POST_LENGTH + FRAME_JPEG_MAX != FRAME_LENGTH_MAX) {
        fprintf(stderr, "test_proto: constante LENGTH_MAX incorrecta\n");
        return 1;
    }

    total = build_frame(g_frame, FRAME_VERSION, 12345, 987654321, 48537);
    if (total != 48558) {
        fprintf(stderr, "test_proto: longitud total esperada 48558, obtuve %zu\n", total);
        return 1;
    }
    if (frame_read_be32(g_frame) != 48554) {
        fprintf(stderr, "test_proto: length esperado 48554\n");
        return 1;
    }

    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, total, &used, &view);
    if (result != FRAME_OK || used != total ||
        view.frame_id != 12345 || view.ts_ms != 987654321 ||
        view.jpeg_len != 48537) {
        fprintf(stderr, "test_proto: frame completo incorrecto\n");
        return 1;
    }

    frame_parser_init(&parser, g_out, sizeof(g_out));
    for (size_t i = 0; i < total; i++) {
        result = frame_parser_feed(&parser, g_frame + i, 1, &used, &view);
        if (i + 1 < total && result != FRAME_NEED_MORE) {
            fprintf(stderr, "test_proto: byte %zu no devolvio NEED_MORE\n", i);
            return 1;
        }
    }
    if (result != FRAME_OK || view.frame_id != 12345) {
        fprintf(stderr, "test_proto: frame byte a byte fallo\n");
        return 1;
    }

    total = build_frame(g_frame, FRAME_VERSION, 1, 2, 4);
    if (total != 25) {
        fprintf(stderr, "test_proto: frame pequeno esperado 25, obtuve %zu\n", total);
        return 1;
    }
    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, total, &used, &view);
    if (result != FRAME_OK || used != total) {
        fprintf(stderr, "test_proto: frame pequeno fallo\n");
        return 1;
    }

    total = build_frame(g_frame, 2, 1, 2, 4);
    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, total, &used, &view);
    if (result != FRAME_ERR_VERSION) {
        fprintf(stderr, "test_proto: version invalida no rechazada\n");
        return 1;
    }

    frame_write_be32(g_frame, 16);
    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, 4, &used, &view);
    if (result != FRAME_ERR_LENGTH) {
        fprintf(stderr, "test_proto: length < 17 no rechazado\n");
        return 1;
    }

    frame_write_be32(g_frame, FRAME_LENGTH_MAX + 1);
    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, 4, &used, &view);
    if (result != FRAME_ERR_LENGTH) {
        fprintf(stderr, "test_proto: length > max no rechazado\n");
        return 1;
    }

    total = build_frame(g_frame, FRAME_VERSION, 1, 2, 4);
    frame_parser_init(&parser, g_out, sizeof(g_out));
    result = frame_parser_feed(&parser, g_frame, total - 1, &used, &view);
    if (result != FRAME_NEED_MORE) {
        fprintf(stderr, "test_proto: frame truncado no devolvio NEED_MORE\n");
        return 1;
    }

    total = build_frame(g_frame, FRAME_VERSION, 1, 2, 20);
    frame_parser_init(&parser, g_out, 10);
    result = frame_parser_feed(&parser, g_frame, total, &used, &view);
    if (result != FRAME_ERR_CAPACITY) {
        fprintf(stderr, "test_proto: capacidad insuficiente no rechazada\n");
        return 1;
    }

    printf("test_proto: OK (framing, partial, errors, 48554/48558)\n");
    return 0;
}
