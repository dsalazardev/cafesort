#ifndef CAFESORT_FRAME_PROTO_H
#define CAFESORT_FRAME_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define FRAME_VERSION 1u
#define FRAME_POST_LENGTH 17u
#define FRAME_JPEG_MAX (512u * 1024u)
#define FRAME_LENGTH_MAX (FRAME_POST_LENGTH + FRAME_JPEG_MAX)

typedef enum {
    FRAME_OK = 0,
    FRAME_NEED_MORE = 1,
    FRAME_ERR_VERSION = -1,
    FRAME_ERR_LENGTH = -2,
    FRAME_ERR_CAPACITY = -3,
    FRAME_ERR_STATE = -4
} frame_result_t;

typedef enum {
    FRAME_STATE_LENGTH = 0,
    FRAME_STATE_META,
    FRAME_STATE_JPEG,
    FRAME_STATE_DONE
} frame_state_t;

typedef struct {
    uint64_t frame_id;
    uint64_t ts_ms;
    const uint8_t *jpeg;
    size_t jpeg_len;
} frame_view_t;

typedef struct {
    frame_state_t state;
    uint8_t len_buf[4];
    size_t len_used;
    uint32_t length;
    uint8_t meta[FRAME_POST_LENGTH];
    size_t meta_used;
    uint8_t *jpeg;
    size_t jpeg_cap;
    size_t jpeg_used;
} frame_parser_t;

uint32_t frame_read_be32(const uint8_t *data);
uint64_t frame_read_be64(const uint8_t *data);
void frame_write_be32(uint8_t *data, uint32_t value);
void frame_write_be64(uint8_t *data, uint64_t value);

void frame_parser_init(frame_parser_t *parser, uint8_t *jpeg, size_t jpeg_cap);
void frame_parser_reset(frame_parser_t *parser);
int frame_parser_started(const frame_parser_t *parser);

/* Consume bytes from data. Returns FRAME_OK when one frame is complete,
 * FRAME_NEED_MORE when more bytes are needed, or a negative error. */
frame_result_t frame_parser_feed(frame_parser_t *parser,
                                 const uint8_t *data, size_t len,
                                 size_t *used, frame_view_t *view);

#endif
